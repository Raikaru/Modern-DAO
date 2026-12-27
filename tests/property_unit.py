"""Assemble a standalone test translation unit from unchanged production definitions.

Only bring in the property and GFF4 routines needed here. Linking whole game
translation units would pull unrelated global constructors and vendor libraries.
No replacement functions are provided by this harness.
"""

from pathlib import Path
import re
import sys

src = Path(__file__).resolve().parents[1] / "source/src"


def production(source, function):
    code = (src / source).read_text()
    matches = list(
        re.finditer(
            r"^[A-Za-z_][^;{}\n]*?\b"
            + re.escape(function)
            + r"\([^;{}]*?\)\s*(?:const\s*)?\n\{.*?^\}",
            code,
            re.M | re.S,
        )
    )
    if len(matches) != 1:
        raise ValueError((source, function, len(matches)))
    return matches[0][0] + "\n"


def prepare():
    code = (src / "Game/CreaturePropertyAttribute.cpp").read_text()
    # Use a small include set. The normal GamePCH brings in campaign startup code.
    code = code.replace(
        '#include "PCH/GamePCH.h"',
        '''#include <algorithm>
#include <functional>
#include <utility>
#include <string>
#include <vector>
#include <map>
#include <list>
#include <hash_map>
#include "C2DASource.h"''',
    )
    other = (src / "Game/CreatureProperties.cpp").read_text()
    code += (
        "\n"
        + re.search(
            r"^ECBase::ECDynArray<CreatureProperty \*> CreatureProperties::s_partyProperties\(0\);",
            other,
            re.M,
        )[0]
        + "\n"
    )
    file_src = (src / "Resources/File.cpp").read_text()
    for ctor in ("Gff4::Block::Block(", "Gff4::File::File("):
        start = file_src.index("\n" + ctor)
        end = file_src.index("\n}", start)
        code += file_src[start : end + 2] + "\n"
    code += '#include "Gff4/ReadAtOffset.h"\n'
    code += (
        "namespace Data {\n"
        + production("Game/CCParty.cpp", "ReadFloatAtOffset")
        + "}\n"
    )
    code += (
        "namespace Gff4 {\n"
        + production("Online/OnlineFeatures.cpp", "ReadUint32")
        + "}\n"
    )
    code += '#include "Gff4/ImageTable.h"\n#include "Gff4/ImageView.h"\n'
    for source, functions in [
        ("Core/Sphere.cpp", ["Gff4::TemplateView::Init"]),
        ("Resources/ImageView.cpp", ["Gff4::ImageView::GetTemplateView"]),
        (
            "Game/CreatureProperties.cpp",
            [
                "CreatureProperty::" + s
                for s in [
                    "GetCurrent",
                    "GetBase",
                    "GetModifier",
                    "AddModifier",
                    "SetModifier",
                    "Regenerate",
                    "SetRegenerationParameter",
                    "SetCurrent",
                ]
            ]
            + [
                "CreaturePropertySimple::GetBase",
                "CreaturePropertyDerived::GetSaveStructType",
                "CreaturePropertyDerived::vf00",
            ]
            + [
                "CreaturePropertyAttribute::" + s
                for s in [
                    "Clone",
                    "GetModifier",
                    "AddModifier",
                    "SetModifier",
                    "GetSaveStructType",
                ]
            ],
        ),
        ("Save/SaveGame.cpp", ["CreatureProperties::GetTotal"]),
        (
            "Resources/File.cpp",
            [
                "Gff4::Template::GetView",
                "Gff4::File::GetTemplateView",
                "Gff4::File::GetTemplateViewRef",
            ],
        ),
        (
            "Resources/ImageView.cpp",
            ["Gff4::TemplateView::GetFieldCount", "Gff4::TemplateView::FindFieldById"],
        ),
        (
            "Game/CCParty.cpp",
            [
                "Gff4::Block::StoreFloat",
                "Gff4::BlockRef::SetFloat",
                "Gff4::Block::ReadFloatAt",
            ],
        ),
        (
            "Online/OnlineFeatures.cpp",
            ["Gff4::BlockRef::SetInt32", "Gff4::Block::ReadUint32Checked"],
        ),
    ]:
        for function in functions:
            code += production(source, function)
    ops = (src / "AI/CAIEvent.cpp").read_text()
    code += ops[ops.index("#define MAXM(") : ops.index("// FUNCTION: 0x0079C2D0")]
    code += production("AI/CAIEvent.cpp", "Math::Clamp")
    code += '\n#include "gameplay.cpp"\n'
    return code


if __name__ == "__main__":
    Path(sys.argv[1]).write_text(prepare())
