#!/usr/bin/env python3
"""Copies the engine's own blend functions out of a source tree, so that the test runs them and not a model."""
import re
import sys

animated, rigid, out, mode = sys.argv[1:5]

FUNCTIONS = [
    r"void CBlendInstance::blend_add\(",
    r"void CBlendInstance::blend_remove\(",
    r"void CKinematicsAnimated::Bone_Motion_Start_IM\(",
    r"void CKinematicsAnimated::Bone_Motion_Stop_IM\(",
    r"void CKinematicsAnimated::LL_IterateBlends\(",
    r"void CKinematicsAnimated::LL_FadeCycle\(",
    r"void CKinematicsAnimated::LL_CloseCycle\(",
    r"void CKinematicsAnimated::IBlendSetup\(",
    r"void CKinematicsAnimated::IFXBlendSetup\(",
    r"CBlend\* CKinematicsAnimated::LL_PlayCycle\(u16 part, MotionID motion_ID, BOOL bMixing",
    r"CBlend\* CKinematicsAnimated::LL_PlayFX\(",
    r"void CKinematicsAnimated::DestroyCycle\(",
    r"void CKinematicsAnimated::LL_UpdateTracks\(",
    r"void CKinematicsAnimated::UpdateTracksLocked\(",
    r"void CKinematicsAnimated::LL_UpdateFxTracks\(",
    r"void CKinematicsAnimated::UpdateTracks\(",
    r"void CKinematicsAnimated::IBlend_Startup\(",
    r"CBlend\* CKinematicsAnimated::IBlend_Create\(",
    r"void CKinematicsAnimated::OnCalculateBones\(",
    r"void CKinematicsAnimated::Bone_Motion_Start\(",
    r"void CKinematicsAnimated::Bone_Motion_Stop\(",
]


def cut(text, pattern):
    m = re.search("^" + pattern, text, re.M)
    if not m:
        return None
    end = text.index("\n}\n", m.start())
    return text[m.start():end + 3]


text = open(animated, encoding="utf-8").read()
parts = []
for pattern in FUNCTIONS:
    body = cut(text, pattern)
    if body is None:
        if "Locked" in pattern and mode == "old":
            continue
        sys.exit("not found: " + pattern)
    parts.append(body)
body = cut(open(rigid, encoding="utf-8").read(), r"void CKinematics::CalculateBones\(")
parts.append(body.replace("void CKinematics::", "void CKinematicsAnimated::"))
code = "\n".join(parts)

if mode == "naive":  # the obvious fix: keep the lock while a callback runs
    code, a = re.subn(r"UCalc_Mutex\.Leave\(\);\n(\s*callback\(&B\);)\n\s*UCalc_Mutex\.Enter\(\);", r"\1", code)
    if a != 1:
        sys.exit("the unlock around the callback was not found")
open(out, "w", encoding="utf-8").write(code)
