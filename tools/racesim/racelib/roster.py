"""Dynamic UNITE v4 roster discovery, skill classification, and 8-slot Quick Start lineup builder.

Follows PoRaceUnreal PRD (BR-2, BR-3, BR-4, BR-7) and docs/spec.md §1.1.
Mirrored in Source/PoRaceUnreal/RaceRegistry.{h,cpp}.
"""

from __future__ import annotations

import hashlib
import json
import pathlib
from collections.abc import Sequence
from dataclasses import dataclass

REPO = pathlib.Path(__file__).resolve().parents[3]
CONTRACT_MAJOR = 4
REQUIRED_PACKAGE_FILES = ("policy.onnx", "policy.json", "policy.training.json", "train_log.csv")

RACING_SKILLS = frozenset({"walk", "run", "sprint", "walk_slow", "loco", "jog", "trot", "trotting_pace"})
GETUP_SKILLS = frozenset({"getup", "get_up", "stand_up", "recover", "self_right_ostrich", "self_right_beetle"})
SPECTATOR_SKILLS = frozenset({"crawl_patrol"})

# Color-blind-safe 8-slot palette (Okabe-Ito-inspired high-contrast RGB floats).
SLOT_COLORS: tuple[tuple[float, float, float], ...] = (
    (0.00, 0.45, 0.70),  # blue
    (0.90, 0.62, 0.00),  # orange
    (0.00, 0.62, 0.45),  # bluish green
    (0.84, 0.37, 0.00),  # vermillion
    (0.80, 0.47, 0.65),  # reddish purple
    (0.34, 0.71, 0.91),  # sky blue
    (0.94, 0.89, 0.26),  # yellow
    (0.95, 0.95, 0.95),  # bright neutral
)


@dataclass
class BrainPackage:
    name: str
    creature: str
    skill: str
    role: str  # "racer" | "getup" | "spectator" | "other"
    eligible_for_race: bool
    reason: str
    onnx_path: pathlib.Path
    model_xml: pathlib.Path | None
    n_obs: int
    n_action: int
    policy_sha256: str
    interface_sha256_16: str
    getup_brain: str | None = None


@dataclass(frozen=True)
class QuickStartSlot:
    slot: int
    label: str
    color: tuple[float, float, float]
    brain: str
    creature: str
    skill: str
    getup_brain: str | None


def _sha256(path: pathlib.Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def _display_name(creature: str) -> str:
    known = {
        "go2": "Go2",
        "unitree_r1_a5": "Unitree R1",
        "audience_worm3": "Audience Worm3",
        "racing_cheetah": "Racing Cheetah",
        "racing_greyhound": "Racing Greyhound",
        "robot_ostrich_racer": "Robot Ostrich",
        "armored_racing_crab": "Racing Crab",
        "racing_beetle_bot": "Racing Beetle",
    }
    return known.get(creature, creature.replace("_", " ").title())


def classify_skill(skill: str, creature: str) -> str:
    """Classify a UNITE brain skill into 'racer', 'getup', 'spectator', or 'other'."""
    sk = (skill or "").strip().lower()
    cid = (creature or "").strip().lower()
    if cid.startswith("audience_") or sk in SPECTATOR_SKILLS:
        return "spectator"
    if sk in GETUP_SKILLS or sk.startswith("self_right"):
        return "getup"
    if sk in RACING_SKILLS:
        return "racer"
    return "other"


def _load_lock(repo_root: pathlib.Path) -> dict[str, dict]:
    lock_path = repo_root / "contracts.lock.json"
    if not lock_path.is_file():
        return {}
    lock = json.loads(lock_path.read_text(encoding="utf-8"))
    return {c["id"]: c for c in lock.get("creatures", []) if isinstance(c, dict) and "id" in c}


def discover_roster(repo_root: pathlib.Path = REPO) -> list[BrainPackage]:
    """Scan unite/brains/ and unite/models/ against contracts.lock.json and classify every package."""
    locked = _load_lock(repo_root)
    brains_root = repo_root / "unite" / "brains"
    models_root = repo_root / "unite" / "models"
    if not brains_root.is_dir():
        return []

    packages: list[BrainPackage] = []
    getup_candidates: dict[str, list[tuple[str, str]]] = {}

    for pkg_dir in sorted(p for p in brains_root.iterdir() if p.is_dir()):
        onnx_path = pkg_dir / "policy.onnx"
        sidecar_path = pkg_dir / "policy.json"
        if not onnx_path.is_file() and not sidecar_path.is_file():
            continue

        problems: list[str] = []
        for fname in REQUIRED_PACKAGE_FILES:
            if not (pkg_dir / fname).is_file():
                problems.append(f"missing {fname}")

        sc: dict = {}
        if sidecar_path.is_file():
            try:
                sc = json.loads(sidecar_path.read_text(encoding="utf-8"))
            except (OSError, json.JSONDecodeError) as exc:
                problems.append(f"invalid policy.json: {exc}")

        creature = str(sc.get("creature") or "").strip()
        skill = str(sc.get("skill") or "").strip()
        role = classify_skill(skill, creature)
        n_obs = int(sc.get("n_obs", -1)) if isinstance(sc.get("n_obs"), int) else -1
        n_action = int(sc.get("n_action", -1)) if isinstance(sc.get("n_action"), int) else -1
        declared_sha = str(sc.get("policy_sha256") or "")
        iface16 = str(sc.get("interface_sha256_16") or str(sc.get("interface_sha256") or "")[:16])

        if not problems:
            if int(sc.get("contract_version", -1)) != CONTRACT_MAJOR:
                problems.append(f"contract_version {sc.get('contract_version')} != {CONTRACT_MAJOR}")
            if sc.get("scope") != "portable":
                problems.append(f"scope {sc.get('scope')!r} != 'portable'")
            if sc.get("ready") is not True or sc.get("portable") is not True:
                problems.append("brain is not ready/portable")
            actual_sha = _sha256(onnx_path)
            if not declared_sha or declared_sha != actual_sha:
                problems.append("policy_sha256 mismatch")
            lock_entry = locked.get(creature)
            if lock_entry is None:
                problems.append(f"creature {creature!r} not in contracts.lock.json")
            else:
                for key in ("interface_sha256", "morphology_sha256", "physics_sha256"):
                    if sc.get(key) != lock_entry["hashes"].get(key):
                        problems.append(f"{key} mismatch vs contracts.lock.json")

        model_dir = models_root / creature if creature else None
        model_xml = (model_dir / "creature.xml") if model_dir and (model_dir / "creature.xml").is_file() else None
        model_contract = (
            (model_dir / "contract.json") if model_dir and (model_dir / "contract.json").is_file() else None
        )
        if not problems and (model_xml is None or model_contract is None):
            problems.append(f"missing deployed model under unite/models/{creature}/")

        if problems:
            eligible = False
            reason = "; ".join(problems)
        elif role == "racer":
            eligible = True
            reason = ""
        elif role == "getup":
            eligible = False
            reason = "fall-recovery brain (paired automatically)"
            getup_candidates.setdefault(creature, []).append((skill.lower(), pkg_dir.name))
        elif role == "spectator":
            eligible = False
            reason = "sideline spectator only"
        else:
            eligible = False
            reason = f"non-racing skill '{skill or 'unknown'}'"

        packages.append(
            BrainPackage(
                name=pkg_dir.name,
                creature=creature,
                skill=skill,
                role=role,
                eligible_for_race=eligible,
                reason=reason,
                onnx_path=onnx_path,
                model_xml=model_xml,
                n_obs=n_obs,
                n_action=n_action,
                policy_sha256=declared_sha,
                interface_sha256_16=iface16,
            )
        )

    def _getup_rank(item: tuple[str, str]) -> tuple[int, int, str]:
        sk, name = item
        sk_prio = 0 if (sk == "getup" or sk.startswith("self_right")) else 1
        # Extract trailing _vN version descending so go2_getup_v3 beats go2_getup_v2.
        ver = 0
        for part in reversed(name.split("_")):
            if part.startswith("v") and part[1:].isdigit():
                ver = int(part[1:])
                break
        return (sk_prio, -ver, name)

    getup_by_creature = {c: min(cands, key=_getup_rank)[1] for c, cands in getup_candidates.items()}
    for pkg in packages:
        if pkg.role == "racer" and pkg.creature in getup_by_creature:
            pkg.getup_brain = getup_by_creature[pkg.creature]

    order = {"racer": 0, "spectator": 1, "getup": 2, "other": 3}
    packages.sort(key=lambda p: (not p.eligible_for_race, order.get(p.role, 9), p.creature, p.name))
    return packages


def eligible_racers(roster: Sequence[BrainPackage]) -> list[BrainPackage]:
    return [p for p in roster if p.eligible_for_race]


def _racer_skill_rank(skill: str) -> int:
    return {"run": 0, "sprint": 0, "walk": 1, "trotting_pace": 2, "trot": 2, "jog": 2, "walk_slow": 3}.get(
        (skill or "").strip().lower(), 4
    )


def _creature_order_key(creature: str) -> tuple[int, str]:
    if creature == "go2":
        return (0, creature)
    if creature == "unitree_r1_a5":
        return (1, creature)
    return (2, creature)


def quick_start_lineup(roster: Sequence[BrainPackage], num_slots: int = 8) -> list[QuickStartSlot]:
    """Fill `num_slots` distinct-creature-first across eligible racers, then remaining brains round-robin."""
    racers = eligible_racers(roster)
    if not racers:
        raise ValueError("no eligible UNITE locomotion agents deployed")
    if num_slots <= 0:
        return []
    by_creature: dict[str, list[BrainPackage]] = {}
    for pkg in racers:
        by_creature.setdefault(pkg.creature, []).append(pkg)
    ordered: list[BrainPackage] = []
    chosen_names: set[str] = set()
    for cid in sorted(by_creature, key=_creature_order_key):
        best = min(by_creature[cid], key=lambda p: (_racer_skill_rank(p.skill), p.name))
        ordered.append(best)
        chosen_names.add(best.name)
    for pkg in racers:
        if pkg.name not in chosen_names:
            ordered.append(pkg)
    slots: list[QuickStartSlot] = []
    for i in range(num_slots):
        pkg = ordered[i % len(ordered)]
        base = _display_name(pkg.creature)
        slots.append(
            QuickStartSlot(
                slot=i,
                label=f"{base} #{i + 1}",
                color=SLOT_COLORS[i % len(SLOT_COLORS)],
                brain=pkg.name,
                creature=pkg.creature,
                skill=pkg.skill,
                getup_brain=pkg.getup_brain,
            )
        )
    return slots
