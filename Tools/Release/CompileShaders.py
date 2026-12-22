"""CompileShaders.py FXC SHADERS_DIR SHADER_MANAGER_CPP OUT_DIR

Compiles every shader TEN loads with fxc, using the names, order and flags of ShaderManager.cpp, for systems whose
D3D compiler can't compile them (Wine). SMAA needs the screen size at compile time: 2560x1440, ultra preset."""
import re
import subprocess
import sys
from pathlib import Path

fxc, shaders, source, out = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3]).read_text(encoding="utf-8-sig"), Path(sys.argv[4]).resolve()
FLAGS = ["/nologo", "/Zpr", "/Ges", "/O3", "/Gis"]
SMAA = ["SMAA_RT_METRICS float4(1.0 / 2560, 1.0 / 1440, 2560, 1440)", "SMAA_PRESET_ULTRA", "SMAA_HLSL_4_1 1"]
LOAD = re.compile(r'\bLoad\(Shader::\w+, "(\w+)", "(\w*)", ShaderType::(\w+)(?:, ([\w.()]+|\{\}))?(?:, \w+)?\);')


def body(name):
    start = source.index(f"void ShaderManager::{name}(")
    return source[start:source.index("\n\t}", start)]


def loads(name):
    """The Load calls of a ShaderManager function in order, called functions included."""
    text = body(name)
    macros = {m[1]: [m[2]] for m in re.finditer(r'(\w+)\["(\w+)"\] = "";', text)}
    for line in text.splitlines()[1:]:
        if called := re.match(r"\s*(Load\w+)\(", line):
            if called[1] != "Load":
                yield from loads(called[1])
        if m := LOAD.search(line):
            yield m[1], m[2], m[3], SMAA if m[4] == "defines" else macros[m[4]] if m[4] and m[4] != "{}" else []


out.mkdir(parents=True, exist_ok=True)
files = {f.stem.lower(): f.name for f in shaders.glob("*.hlsl")}
wrapper = shaders / "CompileShaders.tmp.hlsl"  # Defines the macros: fxc can't take values with spaces or commas.
count = 0
for index, (name, function, kind, defines) in enumerate(loads("LoadShaders")):
    wrapper.write_text("".join(f"#define {d}\n" for d in defines) + f'#include "{files[name.lower()]}"\n')
    for stage in {"Pixel": ["PS"], "Vertex": ["VS"], "PixelAndVertex": ["PS", "VS"]}[kind]:
        target = out / f"{index:02d}_{name}.{stage}.cso"
        result = subprocess.run([fxc, *FLAGS, "/T", stage.lower() + "_5_0", "/E", stage + function,
                                 "/Fo", str(target), wrapper.name], cwd=shaders, capture_output=True, text=True)
        if result.returncode:
            sys.exit(f"{target.name}: {result.stdout}{result.stderr}")
        count += 1

wrapper.unlink()
print(f"{count} shaders of {index + 1} programs in {out}")
