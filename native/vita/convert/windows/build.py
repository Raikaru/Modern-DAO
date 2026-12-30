"""Build the portable Vita area converter and local tree helper with MSVC."""

import argparse
import csv
import os
from pathlib import Path
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
CONVERT = HERE.parent
NATIVE = CONVERT.parent.parent
ROOT = NATIVE.parent


def win(value):
    if not isinstance(value, Path):
        return value
    path = value.resolve()
    return str(path) if os.name == "nt" else "Z:" + path.as_posix()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--arch", choices=("x86", "x64"), required=True)
    parser.add_argument("--build", type=Path, required=True, help="Private intermediate directory")
    parser.add_argument("--out", type=Path, required=True, help="Directory for tools and notices")
    parser.add_argument("--glm", type=Path, help="Parent of glm/glm.hpp for the x64 build")
    parser.add_argument("--compiler", type=Path, help="Native tools directory containing cl.exe")
    args = parser.parse_args()
    arch = args.arch
    if not args.compiler:
        compiler = shutil.which("cl.exe")
        if not compiler:
            parser.error("Open a Visual Studio 2022 Native Tools prompt or set --compiler")
        args.compiler = Path(compiler).resolve().parent
    if args.compiler.name.lower() != arch or os.getenv("VSCMD_ARG_TGT_ARCH", arch).lower() != arch:
        parser.error("Select the " + arch + " compiler and matching libraries")
    if not os.getenv("INCLUDE") or not os.getenv("LIB"):
        parser.error("Set MSVC INCLUDE and LIB")
    if arch == "x64" and not (args.glm and (args.glm/"glm/glm.hpp").is_file()):
        parser.error("Set --glm to the folder containing glm/glm.hpp")
    out, build = args.out.resolve(), args.build.resolve()/arch
    if out == build or out in build.parents or build in out.parents:
        parser.error("Keep the intermediate files separate from the tool directory")
    for folder in (out,build):
        if folder == ROOT or ROOT in folder.parents:
            parser.error("Use folders outside the checkout")
        folder.mkdir(exist_ok=True,parents=True)
    prefix = [] if os.name == "nt" else ["wine"]

    def run(tool, *arguments):
        exe = args.compiler/(tool+".exe")
        subprocess.run([*prefix,str(exe),*map(win,arguments)],cwd=build,check=True)

    includes = [HERE/"includes",NATIVE,ROOT/"source/include",ROOT/"speedtree"]
    if args.glm:
        includes.append(args.glm)
    flags = ["/nologo","/std:c++17","/O2","/MT","/Gy","/EHsc","/W3","/DNDEBUG",
             "/D_CRT_SECURE_NO_WARNINGS","/DDAO_TREE_CACHE","/DDAO_SPEEDTREE_BATCH"]
    flags.extend("/I"+win(path) for path in includes)

    def compile_files(sources):
        run("cl",*flags,"/c",*sources)
        return [file.stem+".obj" for file in sources]

    def link(name, objects, *libs, test=False):
        dest = (build if test else out)/(name+".exe")
        run("link","/nologo","/machine:"+arch,"/subsystem:console","/Brepro","/incremental:no",
            "/opt:ref","/opt:icf","/out:"+win(dest),*objects,*libs)
        if test:
            subprocess.run([*prefix,str(dest)],cwd=build,check=True)

    if arch == "x86":
        with (ROOT/"evidence/amd64-api.csv").open(newline="",encoding="utf-8") as stream:
            names = [row["x86_import"] for row in csv.DictReader(stream) if row["family"]=="SpeedTree"]
        if len(set(names)) != 61 or len(names)!=61 or any(not n.startswith("?") for n in names):
            parser.error("Unexpected tree import table")
        (build/"tree.def").write_text("LIBRARY speedtreert.dll\nEXPORTS\n"+"\n".join(names)+"\n",
                                      encoding="ascii")
        run("lib","/nologo","/machine:x86","/def:tree.def","/out:tree.lib")
        worker = compile_files([ROOT/"speedtree/worker.cpp"])
        link("dao-speedtree-x86",worker,"tree.lib")
    else:
        common = compile_files([NATIVE/"data/resources.cpp"])
        scene = compile_files([NATIVE/"data/dds.cpp",NATIVE/"data/save.cpp",NATIVE/"data/tree_channel.cpp",
                               ROOT/"speedtree/bridge.cpp",NATIVE/"physics/area.cpp",
                               NATIVE/"scene/models.cpp",NATIVE/"scene/world.cpp",NATIVE/"scene/trees.cpp"])
        pack = compile_files([CONVERT/name for name in
                              ("pack.cpp","textures.cpp","blocks.cpp","character.cpp","companion.cpp","simplify.cpp",
                               "material_culling.cpp","preset.cpp")])
        adapter = compile_files([HERE/"xml.cpp"])
        base = common+scene+pack+adapter
        libs = ("xmllite.lib","shlwapi.lib")
        link("adapter_test",adapter+compile_files([HERE/"adapter_test.cpp"]),*libs,test=True)
        link("test",base+compile_files([CONVERT/"test.cpp"]),*libs,test=True)
        # Both source trees contain area.cpp and world.cpp. Give the two
        # campaign readers unique names to preserve the existing PC objects.
        run("cl",*flags,"/c","/Focampaign_world.obj",CONVERT/"world.cpp")
        run("cl",*flags,"/c","/Focampaign_area.obj",NATIVE/"vita/world/area.cpp")
        converter = compile_files([CONVERT/"main.cpp",CONVERT/"area_actors.cpp",CONVERT/"placeables.cpp",CONVERT/"avatars.cpp",
                                   NATIVE/"vita/area/collision_pack.cpp"])
        link("dao_vita_convert",base+converter+["campaign_world.obj","campaign_area.obj"],*libs)
        link("dao_tree_cache",common+compile_files([HERE/"tree_cache.cpp"]),"bcrypt.lib")
        for name in ("Build-Areas.cmd","Windows-Converter.txt","Converter-Notices.txt"):
            text = (HERE/name).read_text(encoding="utf-8")
            (out/name).write_bytes(text.replace("\n","\r\n").encode("utf-8"))
        shutil.copyfile(ROOT/"source/LICENSE",out/"Converter-GPLv3.txt")
    print(f"Built {arch} tools in {out}")


if __name__ == "__main__":
    main()
