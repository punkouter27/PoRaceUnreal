"""One UNITE v4 Go2 in a shared race model: its portable locomotion brain and auto-reset.

Source/PoRaceUnreal/RacerGo2.cpp is the same class line for line. Call order per physics step, before mj_step:
  1. update_state()  (the race does this, then its rules, which may reset or re-command the racer)
  2. control()       (a brain decision every DECIMATION steps, counted from the last reset)
"""

import math

import mujoco
import numpy as np
from go2 import constants as C
from go2.sim import DEFAULT, Policy, find

from racelib import role_obs

T = mujoco.mjtObj

RACING, STUMBLE, FALLEN = "RACING", "STUMBLE", "FALLEN"
LOCO, GETUP = "loco", "getup"

# Timers in physics steps (4 ms). Whole steps make Python and Unreal count alike.
FALLEN_STEPS = 1250  # 5 s down -> reset to the last checkpoint
STALL_STEPS = 2500  # 10 s barely moving while asked to move -> reset
STALL_SPEED = 0.05  # m/s
STUMBLE_Z = 0.7
FALLEN_HEIGHT_FRAC = 0.55
UPRIGHT_RECOVERY_Z = 0.9
UPRIGHT_RECOVERY_HEIGHT_FRAC = 0.75
UPRIGHT_RECOVERY_DECISIONS = 25


class Go2Racer:
    def __init__(self, m, d, prefix, loco: Policy, home_height=0.27, getup: Policy | None = None):
        self.m, self.d, self.prefix = m, d, prefix
        self.loco = loco
        self.getup = getup
        self.home_height = home_height
        f = lambda t, n, name: find(m, t, n, prefix + name)  # noqa: E731
        self.act = np.array([f(T.mjOBJ_ACTUATOR, m.nu, a) for a in C.ACTUATOR_NAMES])
        joints = [f(T.mjOBJ_JOINT, m.njnt, j) for j in C.JOINT_NAMES]
        self.qadr, self.vadr = m.jnt_qposadr[joints], m.jnt_dofadr[joints]
        self.base = f(T.mjOBJ_BODY, m.nbody, C.ROOT_BODY)
        root = m.body_jntadr[self.base]
        self.root_q, self.root_v = int(m.jnt_qposadr[root]), int(m.jnt_dofadr[root])
        assert min(min(joints), self.act.min(), self.base) >= 0, f"model has no Go2 with prefix {prefix!r}"
        self.contract = role_obs.contract_for("go2")
        self.iface = role_obs.for_policy(loco, C.JOINT_NAMES, self.contract)
        self.getup_iface = role_obs.for_policy(getup, C.JOINT_NAMES, self.contract) if getup is not None else None
        self.spawn = (0.0, 0.0, home_height)
        self.spawn_yaw = 0.0
        self.target = np.zeros(3, np.float64)  # the race's command (vx, vy, yaw rate); slewed into self.cmd
        self.resets = 0
        self._clear()

    def _clear(self):
        self.mode = LOCO
        self.cmd = np.zeros(3, np.float32)
        self.last_action = np.zeros(C.NU, np.float32)
        self.phase = 0  # physics steps since the last reset: a decision when phase % DECIMATION == 0
        self.decisions = 0
        self.fallen_steps = 0
        self.stalled_steps = 0
        self.upright_decisions = 0
        self.state = RACING

    # --- state -------------------------------------------------------------------------------------------------------
    def up_z(self):
        """z of the base's up axis in the world, from the root quaternion (w, x, y, z)."""
        qx, qy = float(self.d.qpos[self.root_q + 4]), float(self.d.qpos[self.root_q + 5])
        return 1.0 - 2.0 * (qx * qx + qy * qy)

    def pos(self):
        return float(self.d.qpos[self.root_q]), float(self.d.qpos[self.root_q + 1])

    def yaw(self):
        w, x, y, z = (float(v) for v in self.d.qpos[self.root_q + 3 : self.root_q + 7])
        return math.atan2(2.0 * (w * z + x * y), 1.0 - 2.0 * (y * y + z * z))

    def planar_speed2(self):
        vx, vy = float(self.d.qvel[self.root_v]), float(self.d.qvel[self.root_v + 1])
        return vx * vx + vy * vy

    @property
    def locomoting(self):
        return self.mode == LOCO

    @property
    def recovering(self):
        return self.mode == GETUP or self.state == FALLEN

    def update_state(self):
        """Race state from the base up vector & height; optional getup hook + 5 s reset fallback. True = it reset."""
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
        nan = math.isnan(z) or math.isnan(self.d.qvel[self.root_v])
        if nan or self.fallen_steps > FALLEN_STEPS or self.stalled_steps > STALL_STEPS:
            self.reset_to_spawn()
            self.resets += 1
            return True
        return False

    # --- the brain ---------------------------------------------------------------------------------------------------
    def control(self):
        if self.phase % C.DECIMATION == 0:
            self.decide()
        self.phase += 1

    def decide(self):
        d = self.d
        if self.mode == GETUP and self.getup is not None and self.getup_iface is not None:
            cmd = np.zeros(3, np.float32)
            active_iface = self.getup_iface
            active_policy = self.getup
            self.cmd[:] = 0
        else:
            tgt = self.target.astype(np.float32)
            self.cmd = (self.cmd + np.clip(tgt - self.cmd, -C.CMD_SLEW_STEP, C.CMD_SLEW_STEP)).astype(np.float32)
            cmd = self.cmd
            active_iface = self.iface
            active_policy = self.loco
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
            t=self.decisions * C.CTRL_DT,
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
        """Back on its feet at the spawn point (the last checkpoint), home pose, still; brain starts fresh."""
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
        d.qpos[self.qadr] = DEFAULT
        d.ctrl[self.act] = DEFAULT
        self._clear()
        mujoco.mj_forward(m, d)

    def knock_over(self):
        """Flip onto its back in place (the race's -flip-at test)."""
        d = self.d
        d.qpos[self.root_q + 2] = 0.45
        d.qpos[self.root_q + 3 : self.root_q + 7] = [0.0, 1.0, 0.0, 0.0]
        d.qvel[self.root_v : self.root_v + 6] = 0
        mujoco.mj_forward(self.m, d)

    def restart_command_ramp(self):
        """The slewed command back to 0: frees a racer that braced against a fast command from a standstill."""
        self.cmd[:] = 0
