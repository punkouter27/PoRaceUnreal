"""CPU MuJoCo reference for the UNITE v4 Go2: role observation, action map and timing.

Only needs mujoco, numpy and onnxruntime (no JAX), so it runs on Windows outside the trainer image.
Used by the reference race (race.py) and parity checks. The Unreal controller mirrors this file.

Control step (50 Hz), in this order:
  1. slew the command toward its target (CMD_SLEW)
  2. build the UNITE v4 quadruped role observation (67 floats) from the state *before* the step
  3. action = policy(obs)
  4. ctrl = contract RoleActionMap targets(action)
  5. DECIMATION physics steps
"""

from pathlib import Path

import mujoco
import numpy as np
from racelib import role_obs

from . import constants as C

Q, V = slice(7, C.NQ_ROBOT), slice(6, C.NV_ROBOT)
DEFAULT = np.array(C.DEFAULT_POSE, np.float32)
BRAINS = C.APP_ROOT / "unite" / "brains"


class Policy:
    """An exported UNITE ONNX brain: float32 obs (1, n_obs) -> float32 action (n_action,)."""

    def __init__(self, path):
        import onnxruntime as ort

        self.path = Path(path)
        so = ort.SessionOptions()
        so.intra_op_num_threads = 1  # deterministic and fast enough for a 3-layer MLP
        self.session = ort.InferenceSession(str(self.path), so, providers=["CPUExecutionProvider"])
        self.input = self.session.get_inputs()[0].name
        self.obs_size = int(self.session.get_inputs()[0].shape[-1])
        self.num_obs = self.obs_size
        self.num_actions = int(self.session.get_outputs()[0].shape[-1])

    def __call__(self, obs):
        return self.session.run(None, {self.input: np.asarray(obs, np.float32).reshape(1, -1)})[0].reshape(-1)

    def act(self, obs):
        return self(obs)


def find(m, objtype, count, short):
    """Id of the object named `short`, or carrying it as a "_"-suffix (URLab prefixes names with the actor's). -1 = none."""
    for i in range(count):
        name = mujoco.mj_id2name(m, objtype, i) or ""
        if name == short or name.endswith("_" + short):
            return i
    return -1


def qpos_slot(m, slot):
    """qpos address of a slot as contract.py names it: "joint", "joint[k]" or "@body[k]" (RaceNames.h QposSlot)."""
    base, k = (slot[: slot.rindex("[")], int(slot[slot.rindex("[") + 1 : -1])) if slot.endswith("]") else (slot, 0)
    if base.startswith("@"):
        b = find(m, mujoco.mjtObj.mjOBJ_BODY, m.nbody, base[1:])
        j = m.body_jntadr[b] if b >= 0 and m.body_jntnum[b] > 0 else -1
    else:
        j = find(m, mujoco.mjtObj.mjOBJ_JOINT, m.njnt, base)
    return int(m.jnt_qposadr[j]) + k if j >= 0 else -1


class Go2Sim:
    def __init__(self, scene=C.SCENE_XML, model=None, home=None):
        """`model`: a compiled model to drive instead of the scene file (URLab's .mjb, names prefixed).
        `home`: {qpos address: value} start pose for a model without the "home" keyframe."""
        self.m = model if model is not None else mujoco.MjModel.from_xml_path(str(scene))
        m, T = self.m, mujoco.mjtObj
        self.d = mujoco.MjData(m)
        self.home = home
        self.act = np.array([find(m, T.mjOBJ_ACTUATOR, m.nu, a) for a in C.ACTUATOR_NAMES])
        joints = [find(m, T.mjOBJ_JOINT, m.njnt, j) for j in C.JOINT_NAMES]
        self.qadr, self.vadr = m.jnt_qposadr[joints], m.jnt_dofadr[joints]
        root = m.body_jntadr[find(m, T.mjOBJ_BODY, m.nbody, C.ROOT_BODY)]
        self.root_q, self.root_v = int(m.jnt_qposadr[root]), int(m.jnt_dofadr[root])
        assert min(self.act.min(), min(joints), root) >= 0, "model is missing a contract name"
        self.contract = role_obs.contract_for("go2")
        self._iface_cache: dict[Path, role_obs.RoleInterface] = {}
        self.reset()

    def _iface(self, policy: Policy) -> role_obs.RoleInterface:
        iface = self._iface_cache.get(policy.path)
        if iface is None:
            iface = role_obs.for_policy(policy, C.JOINT_NAMES, self.contract)
            self._iface_cache[policy.path] = iface
        return iface

    def reset(self):
        if self.home is None:
            mujoco.mj_resetDataKeyframe(self.m, self.d, 0)
        else:
            mujoco.mj_resetData(self.m, self.d)
            for adr, value in self.home.items():
                self.d.qpos[adr] = value
        self.d.ctrl[self.act] = DEFAULT
        mujoco.mj_forward(self.m, self.d)
        self.last_action = np.zeros(C.NU, np.float32)
        self.command = np.zeros(3, np.float32)
        self.decisions = 0

    # --- state -----------------------------------------------------------------------------------------------------
    def upright(self):
        """z of the base's up axis in the world, from the root quaternion (w, x, y, z)."""
        qx, qy = float(self.d.qpos[self.root_q + 4]), float(self.d.qpos[self.root_q + 5])
        return 1.0 - 2.0 * (qx * qx + qy * qy)

    def gyro(self):
        return self.d.qvel[self.root_v + 3 : self.root_v + 6]

    # --- observations ----------------------------------------------------------------------------------------------
    def obs_joystick(self, iface: role_obs.RoleInterface | None = None):
        d = self.d
        st = role_obs.RoleState(
            q=d.qpos[self.qadr].copy(),
            dq=d.qvel[self.vadr].copy(),
            imu_quat=d.qpos[self.root_q + 3 : self.root_q + 7].copy(),
            gyro=d.qvel[self.root_v + 3 : self.root_v + 6].copy(),
        )
        builder = iface if iface is not None else role_obs.RoleInterface(self.contract, C.JOINT_NAMES)
        return builder.build(st, self.last_action, self.command, t=self.decisions * C.CTRL_DT).copy()

    # --- stepping --------------------------------------------------------------------------------------------------
    def physics(self, n=C.DECIMATION):
        for _ in range(n):
            mujoco.mj_step(self.m, self.d)

    def step_joystick(self, policy, command_target):
        iface = self._iface(policy)
        target = np.asarray(command_target, np.float32)
        self.command = self.command + np.clip(target - self.command, -C.CMD_SLEW_STEP, C.CMD_SLEW_STEP)
        obs = self.obs_joystick(iface)
        action = np.asarray(policy(obs), np.float32).reshape(-1)
        self.d.ctrl[self.act] = iface.targets(action)
        self.physics()
        self.last_action = action
        self.decisions += 1
        return obs, action


def brain(name) -> Policy:
    p = Path(name)
    return Policy(p if p.suffix == ".onnx" and p.exists() else BRAINS / name / "policy.onnx")
