"""One UNITE v4 creature in a shared race model (Go2, Unitree R1, etc.): locomotion + optional getup hook.

Driven directly from ``unite/models/<creature>/contract.json`` via ``racelib.role_obs``.
Call order per physics step, before ``mj_step``:
  1. ``update_state()``  (race calls this, then rules, which may reset or re-command)
  2. ``control()``       (brain decision every ``DECIMATION`` steps at 50 Hz)
"""

from __future__ import annotations

import math

import mujoco
import numpy as np
from go2.sim import Policy, find

from racelib import role_obs

T = mujoco.mjtObj

RACING, STUMBLE, FALLEN = "RACING", "STUMBLE", "FALLEN"
LOCO, GETUP = "loco", "getup"
POST_FINISH_NONE, POST_FINISH_HOLD, POST_FINISH_CELEBRATE = "none", "hold", "celebrate"

# Timers in physics steps (4 ms race clock). Whole steps make Python and Unreal count alike.
DECIMATION = 5  # 5 * 0.004 s = 0.02 s (50 Hz)
CTRL_DT = 0.02
CMD_SLEW_STEP = 0.04  # 2.0/s * 0.02 s
FALLEN_STEPS = 1250  # 5 s down -> reset to last checkpoint (fallback when no getup brain or recovery fails)
STALL_STEPS = 2500  # 10 s barely moving while asked to move -> reset
STALL_SPEED = 0.05  # m/s
STUMBLE_Z = 0.7
FALLEN_HEIGHT_FRAC = 0.55
UPRIGHT_RECOVERY_Z = 0.9
UPRIGHT_RECOVERY_HEIGHT_FRAC = 0.75
UPRIGHT_RECOVERY_DECISIONS = 25  # 0.5 s sustained upright at 50 Hz


class UniteRacer:
    def __init__(
        self,
        m: mujoco.MjModel,
        d: mujoco.MjData,
        creature_id: str,
        prefix: str,
        loco: Policy,
        home_height: float,
        getup: Policy | None = None,
        victory_hop: Policy | None = None,
        hold_pose: Policy | None = None,
    ):
        self.m, self.d = m, d
        self.creature_id = creature_id
        self.prefix = prefix
        self.loco = loco
        self.getup = getup
        self.victory_hop = victory_hop
        self.hold_pose = hold_pose
        self.home_height = float(home_height)

        self.contract = role_obs.contract_for(creature_id)
        joints_meta = self.contract["morphology"]["joints"]
        self.joint_names = [j["name"] for j in joints_meta]
        self.actuator_names = [j["actuator"] for j in joints_meta]
        self.default_pose = np.array([float(j.get("default") or 0.0) for j in joints_meta], dtype=np.float32)
        self.root_body_name = self.contract["morphology"]["root_body"]

        f = lambda t, n, name: find(m, t, n, prefix + name)  # noqa: E731
        self.act = np.array([f(T.mjOBJ_ACTUATOR, m.nu, a) for a in self.actuator_names])
        joints = [f(T.mjOBJ_JOINT, m.njnt, j) for j in self.joint_names]
        self.qadr, self.vadr = m.jnt_qposadr[joints], m.jnt_dofadr[joints]
        self.base = f(T.mjOBJ_BODY, m.nbody, self.root_body_name)
        root = m.body_jntadr[self.base]
        self.root_q, self.root_v = int(m.jnt_qposadr[root]), int(m.jnt_dofadr[root])
        assert min(min(joints), int(self.act.min()), self.base) >= 0, (
            f"model has no {creature_id!r} with prefix {prefix!r}"
        )

        self.iface = role_obs.for_policy(loco, self.joint_names, self.contract)
        self.getup_iface = role_obs.for_policy(getup, self.joint_names, self.contract) if getup is not None else None
        self.victory_hop_iface = (
            role_obs.for_policy(victory_hop, self.joint_names, self.contract) if victory_hop is not None else None
        )
        self.hold_pose_iface = (
            role_obs.for_policy(hold_pose, self.joint_names, self.contract) if hold_pose is not None else None
        )
        self.n_action = int(self.iface.n_action)

        self.spawn = (0.0, 0.0, self.home_height)
        self.spawn_yaw = 0.0
        self.target = np.zeros(3, np.float64)
        self.resets = 0
        self._clear()

    def _clear(self):
        self.mode = LOCO
        self.post_finish_mode = POST_FINISH_NONE
        self.cmd = np.zeros(3, np.float32)
        self.last_action = np.zeros(self.n_action, np.float32)
        self.phase = 0
        self.decisions = 0
        self.fallen_steps = 0
        self.stalled_steps = 0
        self.upright_decisions = 0
        self.state = RACING

    # --- state -------------------------------------------------------------------------------------------------------
    def up_z(self) -> float:
        """z of the base's up axis in the world, from the root quaternion (w, x, y, z)."""
        qx, qy = float(self.d.qpos[self.root_q + 4]), float(self.d.qpos[self.root_q + 5])
        return 1.0 - 2.0 * (qx * qx + qy * qy)

    def pos(self) -> tuple[float, float]:
        return float(self.d.qpos[self.root_q]), float(self.d.qpos[self.root_q + 1])

    def yaw(self) -> float:
        w, x, y, z = (float(v) for v in self.d.qpos[self.root_q + 3 : self.root_q + 7])
        return math.atan2(2.0 * (w * z + x * y), 1.0 - 2.0 * (y * y + z * z))

    def planar_speed2(self) -> float:
        vx, vy = float(self.d.qvel[self.root_v]), float(self.d.qvel[self.root_v + 1])
        return vx * vx + vy * vy

    @property
    def locomoting(self) -> bool:
        return self.mode == LOCO

    @property
    def recovering(self) -> bool:
        return self.mode == GETUP or self.state == FALLEN

    def update_state(self) -> bool:
        """Running <-> Recovering hook with 5 s checkpoint reset fallback. True = it reset."""
        up = self.up_z()
        z = float(self.d.qpos[self.root_q + 2])
        is_fallen = up <= 0.0 or z < FALLEN_HEIGHT_FRAC * self.home_height
        if is_fallen:
            self.state = FALLEN
            if self.getup is not None and self.mode != GETUP:
                self.mode = GETUP
                self.upright_decisions = 0
                self.cmd[:] = 0
        elif up < STUMBLE_Z:
            self.state = STUMBLE
        else:
            self.state = RACING

        if self.state == FALLEN or self.mode == GETUP:
            self.fallen_steps += 1
        elif self.state == RACING and self.mode == LOCO:
            self.fallen_steps = 0

        t = self.target
        wants = float(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]) > 0.01
        self.stalled_steps = (
            self.stalled_steps + 1
            if self.mode == LOCO and wants and self.planar_speed2() < STALL_SPEED * STALL_SPEED
            else 0
        )
        nan = math.isnan(z) or math.isnan(float(self.d.qvel[self.root_v]))
        if nan or self.fallen_steps > FALLEN_STEPS or self.stalled_steps > STALL_STEPS:
            self.reset_to_spawn()
            self.resets += 1
            return True
        return False

    # --- brain -------------------------------------------------------------------------------------------------------
    def control(self):
        if self.phase % DECIMATION == 0:
            self.decide()
        self.phase += 1

    def select_active_brain(self):
        if self.mode == GETUP and self.getup is not None and self.getup_iface is not None:
            return self.getup, self.getup_iface
        if (
            self.post_finish_mode == POST_FINISH_CELEBRATE
            and self.victory_hop is not None
            and self.victory_hop_iface is not None
        ):
            return self.victory_hop, self.victory_hop_iface
        if (
            self.post_finish_mode == POST_FINISH_HOLD
            and self.hold_pose is not None
            and self.hold_pose_iface is not None
        ):
            return self.hold_pose, self.hold_pose_iface
        return self.loco, self.iface

    def decide(self):
        d = self.d
        if (self.mode == GETUP and self.getup is not None and self.getup_iface is not None) or (
            self.post_finish_mode != POST_FINISH_NONE
        ):
            cmd = np.zeros(3, np.float32)
            self.cmd[:] = 0
        else:
            tgt = self.target.astype(np.float32)
            self.cmd = (self.cmd + np.clip(tgt - self.cmd, -CMD_SLEW_STEP, CMD_SLEW_STEP)).astype(np.float32)
            cmd = self.cmd
        active_policy, active_iface = self.select_active_brain()

        state = role_obs.RoleState(
            q=d.qpos[self.qadr].copy(),
            dq=d.qvel[self.vadr].copy(),
            imu_quat=d.qpos[self.root_q + 3 : self.root_q + 7].copy(),
            gyro=d.qvel[self.root_v + 3 : self.root_v + 6].copy(),
        )
        obs = active_iface.obs.build(
            state,
            self.last_action,
            cmd,
            t=self.decisions * CTRL_DT,
            gait_period_s=role_obs.DEFAULT_GAIT_PERIOD_S,
        )
        action = np.asarray(active_policy(obs), np.float32).reshape(-1)
        action = np.where(np.isfinite(action), action, 0.0).astype(np.float32)
        d.ctrl[self.act] = active_iface.targets(action)
        self.last_action = action
        self.decisions += 1

        if self.mode == GETUP and self.getup is not None:
            z = float(d.qpos[self.root_q + 2])
            if self.up_z() > UPRIGHT_RECOVERY_Z and z >= UPRIGHT_RECOVERY_HEIGHT_FRAC * self.home_height:
                self.upright_decisions += 1
                if self.upright_decisions >= UPRIGHT_RECOVERY_DECISIONS:
                    self.mode = LOCO
                    self.upright_decisions = 0
                    self.cmd[:] = 0
                    self.fallen_steps = 0
            else:
                self.upright_decisions = 0

    # --- race hooks --------------------------------------------------------------------------------------------------
    def reset_to_spawn(self):
        m, d = self.m, self.d
        d.qvel[self.root_v : self.root_v + 6] = 0
        d.qvel[self.vadr] = 0
        x, y, z = self.spawn
        d.qpos[self.root_q : self.root_q + 7] = [
            x,
            y,
            z,
            math.cos(self.spawn_yaw * 0.5),
            0.0,
            0.0,
            math.sin(self.spawn_yaw * 0.5),
        ]
        d.qpos[self.qadr] = self.default_pose
        d.ctrl[self.act] = self.default_pose
        self._clear()
        mujoco.mj_forward(m, d)

    def knock_over(self):
        """Flip onto its back in place (the race's -flip-at test)."""
        d = self.d
        d.qpos[self.root_q + 2] = min(self.home_height, 0.45)
        d.qpos[self.root_q + 3 : self.root_q + 7] = [0.0, 1.0, 0.0, 0.0]
        d.qvel[self.root_v : self.root_v + 6] = 0
        mujoco.mj_forward(self.m, d)

    def restart_command_ramp(self):
        self.cmd[:] = 0
