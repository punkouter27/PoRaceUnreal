"""Go2 constants shared by the reference race and the runtime checks. Single source of truth for ordering.
(The trainer kept its own copy in go2/constants.py; the retired PoRaceUnreal task trainer, removed 2026-12-02.)

Order everywhere (qpos[7:], qvel[6:], ctrl, obs slices, action index): FL, FR, RL, RR x hip, thigh, calf.
docs/joint_order.md is the human copy of the same table and must stay in sync.
"""

from pathlib import Path

ROOT_PATH = Path(__file__).resolve().parent.parent  # tools/racesim
APP_ROOT = ROOT_PATH.parent.parent  # the repo root
DATA_PATH = APP_ROOT / "data"  # runtime data: models, brains, tracks, cards
ASSET_PATH = APP_ROOT / "unite" / "models" / "go2"
SCENE_XML = ASSET_PATH / "scene.xml"
ROBOT_XML = ASSET_PATH / "creature.xml"

LEGS = ["FL", "FR", "RL", "RR"]
JOINT_NAMES = [f"{leg}_{j}_joint" for leg in LEGS for j in ("hip", "thigh", "calf")]
ACTUATOR_NAMES = [f"{leg}_{j}" for leg in LEGS for j in ("hip", "thigh", "calf")]
FEET_SITES = [f"{leg}_foot" for leg in LEGS]
FEET_GEOMS = LEGS
FEET_POS_SENSOR = [f"{leg}_pos" for leg in LEGS]
FEET_LINVEL_SENSOR = [f"{leg}_global_linvel" for leg in LEGS]
FEET_CONTACT_SENSOR = [f"{leg}_floor_found" for leg in LEGS]

ROOT_BODY = "base"
IMU_SITE = "imu"
UPVECTOR_SENSOR = "upvector"
GLOBAL_LINVEL_SENSOR = "global_linvel"
GLOBAL_ANGVEL_SENSOR = "global_angvel"
LOCAL_LINVEL_SENSOR = "local_linvel"
ACCELEROMETER_SENSOR = "accelerometer"
GYRO_SENSOR = "gyro"

# Contract values (UNITE v4 go2 contract).
SIM_DT = 0.004
CTRL_DT = 0.02
DECIMATION = 5
KP = 35.0
KD = 0.5
FORCERANGE = 24.0
ACTION_SCALE = 0.17142857142857143
NQ_ROBOT = 19
NV_ROBOT = 18
NU = 12
NQ = NQ_ROBOT
NV = NV_ROBOT
DEFAULT_POSE = [0.0, 0.9, -1.8] * 4
TOTAL_ROBOT_MASS = 6.921 + 4 * (0.678 + 1.152 + 0.241352)

OBS_JOYSTICK = 67  # UNITE v4 quadruped role obs (4 * 12 + 19)

# Command slew limit applied by every controller (eval, reference recorder, Unity Go2Controller): the commanded
# (vx, vy, yaw rate) moves toward the requested value by at most this much per second. Without it the policy
# braces instead of walking when a forward command >= 1.3 m/s arrives at standstill (see rl_optimization_log.md).
CMD_SLEW = 6.0
CMD_SLEW_STEP = CMD_SLEW * CTRL_DT
