#!/usr/bin/env python3
"""Copies the engine's own functions out of a source tree, so that the test runs them and not a model."""
import re
import sys

tree, out = sys.argv[1:3]


def cut(name, pattern, end="\n}\n", needed=True):
    text = open(tree + "/" + name, encoding="utf-8", errors="replace").read()
    m = re.search("^" + pattern, text, re.M)
    if not m:
        if needed:
            sys.exit("not found in " + name + ": " + pattern)
        return ""
    return text[m.start():text.index(end, m.start()) + len(end)] + "\n"


torso = "stalker_animation_torso.cpp"
skeleton = "SkeletonAnimated.cpp"
with open(out + "/weapon_enum.inc", "w") as f:
    f.write(cut("Weapon.h", r"\tenum EWeaponSubStates", "\t};\n"))
with open(out + "/torso.inc", "w") as f:
    f.write(cut(torso, r"static u32 reload_animation_index\(", needed=False))
    f.write(cut(torso, r"MotionID CStalkerAnimationManager::weapon_animation\("))
with open(out + "/skeleton.inc", "w") as f:
    f.write(cut(skeleton, r"CMotionDef\* CKinematicsAnimated::PlayableMotionDef\(", needed=False))
    f.write(cut(skeleton, r"CBlend\* CKinematicsAnimated::IBlend_Create\("))
    f.write(cut(skeleton, r"void CKinematicsAnimated::IBlendSetup\("))
    f.write(cut(skeleton, r"CBlend\* CKinematicsAnimated::LL_PlayCycle\(u16 part, MotionID motion_ID, BOOL bMixing"))
    f.write(cut(skeleton, r"CBlend\* CKinematicsAnimated::LL_PlayCycle\(u16 part, MotionID motion_ID, BOOL bMixIn"))
    f.write(cut(skeleton, r"CBlend\* CKinematicsAnimated::PlayCycle\(MotionID motion_ID"))
with open(out + "/global.inc", "w") as f:
    f.write(cut("stalker_animation_global.cpp", r"MotionID CStalkerAnimationManager::global_critical_hit\("))
