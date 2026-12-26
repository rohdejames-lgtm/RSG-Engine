"""extract.py <SkeletonCustom.cpp> <SkeletonX.cpp> <SkeletonX.h> <out>: the functions that make marks, unchanged"""
import re
import sys

custom, skin, header = (open(p, newline="").read().replace("\r\n", "\n") for p in sys.argv[1:4])


def cut(text, first, required=True):
    """From the line that starts with first to the closing brace in column 0"""
    at = text.find("\n" + first)
    if at < 0:
        if required:
            sys.exit("not found: " + first)
        return ""
    end = re.compile(r"^\};?$", re.M).search(text, at)
    return text[at + 1:end.end()] + "\n\n"


out = ""
for n in "1234":
    out += cut(skin, "void get_pos_bones(const vertBoned%sW&" % n)
if "SkinnedVertexCache" in header:
    out += "SkinnedVertexCache<Fvector>& begin_skinned_vertices();\n"
out += cut(header, "template <typename T_vertex, typename T_buffer>\nBOOL pick_bone(")
a = skin.index("// Fill Vertices\n")
out += skin[a:skin.index("#if defined(USE_DX10)", a)]
out += cut(custom, "void BuildMatrix(")
for first in ("struct CKinematics::wallmark_job", "struct CKinematics::wallmark_batch", "void CKinematics::begin_wallmark_batch",
              "void CKinematics::end_wallmark_batch", "intrusive_ptr<CSkeletonWallmark> CKinematics::BuildWallmark",
              "void CKinematics::KeepWallmark", "void CKinematics::ForgetWallmark"):
    out += cut(custom, first, False)
out += cut(custom, "void CKinematics::AddWallmark(")
out += cut(custom, "void CKinematics::ClearWallmarks(")
out += cut(custom, "void CKinematics::CalculateWallmarks(")
out += cut(custom, "static ICF Fvector skin_wallmark_corner(", False)
out += cut(custom, "static u32 wallmark_color(", False)
out += cut(custom, "void CKinematics::RenderWallmark(")
out += cut(custom, "void CKinematics::PlaceWallmark(", False)
open(sys.argv[4], "w").write(out)
