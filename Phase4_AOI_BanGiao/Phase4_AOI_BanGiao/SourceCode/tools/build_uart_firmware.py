"""Compile every CubeIDE source into a separate directory, then link.

Reuses CubeIDE compiler options while resolving source paths relative to the
current checkout. Does not require the old absolute source paths to exist.
Run from SourceCode: python tools/build_uart_firmware.py
"""
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path
import argparse
import os
import shlex
import subprocess

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--output-dir', default='.uart_validation/full')
parser.add_argument('--jobs', type=int, default=6)
options = parser.parse_args()
build = root / "Application/STM32N6570-DK/STM32CubeIDE/Debug"
out = root / options.output_dir
out.mkdir(parents=True, exist_ok=True)
gcc = next(Path("C:/ST/STM32CubeIDE_2.0.0/STM32CubeIDE/plugins").glob(
    "**/arm-none-eabi-gcc.exe"))
keys = [x.removeprefix("./") for x in shlex.split((build / "objects.list").read_text())]
extra = "Drivers/STM32N6xx_HAL_Driver/stm32n6xx_hal_uart_ex.o"
if extra not in keys:
    keys.append(extra)


def tool_path(path):
    # Native ST/GNU tools use narrow Windows file APIs. Relative ASCII paths
    # work even when the checkout itself is under Vietnamese directory names.
    return os.path.relpath(path, build).replace('\\', '/')


def compile_one(key):
    if key == extra:
        mk = (build / "Application/subdir.mk").read_text()
        marker = "Application/main.o:"
        source = root / "STM32Cube_FW_N6/Drivers/STM32N6xx_HAL_Driver/Src/stm32n6xx_hal_uart_ex.c"
    else:
        mk = (build / Path(key).parent / "subdir.mk").read_text()
        marker = key.replace(" ", "\\ ") + ":"
        dependency = mk[mk.index(marker):].splitlines()[0].split(": ", 1)[1]
        original = shlex.split(dependency)[0]
        source = (root / original.split("/SourceCode/", 1)[1]
                  if '/SourceCode/' in original else build / original)
    block = mk[mk.index(marker):].splitlines()
    command = next(line.strip() for line in block[1:]
                   if line.strip().startswith("arm-none-eabi-gcc "))
    tokens = shlex.split(command)[1:]
    obj = out / key
    obj.parent.mkdir(parents=True, exist_ok=True)
    for i, token in enumerate(tokens):
        if token == "$<":
            tokens[i] = tool_path(source)
        elif token == "$@":
            tokens[i] = tool_path(obj)
        elif token.startswith("-MF"):
            tokens[i] = "-MF" + tool_path(obj.with_suffix(".d"))
        elif token.startswith("-MT"):
            tokens[i] = "-MT" + tool_path(obj)
    result = subprocess.run([str(gcc)] + tokens, cwd=build,
                            capture_output=True, text=True, encoding='utf-8', errors='replace')
    return key, result


errors = []
warnings = []
with ThreadPoolExecutor(max_workers=options.jobs) as pool:
    jobs = [pool.submit(compile_one, key) for key in keys]
    for index, future in enumerate(as_completed(jobs), 1):
        key, result = future.result()
        if result.returncode:
            errors.append(key + "\n" + result.stdout + result.stderr)
        elif result.stderr:
            warnings.append(key + "\n" + result.stderr)
        if index % 50 == 0 or index == len(keys):
            print(f"Compiled {index}/{len(keys)} units; {len(errors)} errors", flush=True)
(out / "compiler.log").write_text("\n".join(errors + warnings), encoding="utf-8")
if errors:
    print("\n".join(errors)[:12000])
    raise SystemExit(1)

args = ["-o", tool_path(out / "uart_injection.elf"), *[tool_path(out / key) for key in keys],
        "-mcpu=cortex-m55", "-T" + tool_path(build.parent / "STM32N657xx.ld"),
        "--specs=nosys.specs", "-Wl,-Map=" + tool_path(out / "uart_injection.map"),
        "-Wl,--gc-sections", "-static", "-Wl,--cmse-implib",
        "-Wl,--out-implib=" + tool_path(out / "secure_nsclib.o"),
        "-L../../../../Middlewares/stedgeai-lib/Lib/GCC/ARMCortexM55",
        "-Wl,--no-warn-rwx-segments", "--specs=nano.specs", "-mfpu=fpv5-d16",
        "-mfloat-abi=hard", "-mthumb", "-u", "_printf_float",
        "-Wl,--start-group", "-l:NetworkRuntime1200_CM55_GCC.a", "-lc", "-lm", "-Wl,--end-group"]
response = out / "link.rsp"
response.write_text("\n".join('"' + arg.replace("\\", "/") + '"'
                              for arg in args), encoding="utf-8")
subprocess.run([str(gcc), "@" + tool_path(response)], cwd=build, check=True)
subprocess.run([str(gcc.parent / "arm-none-eabi-objcopy.exe"), "-O", "binary",
                tool_path(out / "uart_injection.elf"), tool_path(out / "uart_injection.bin")], cwd=build, check=True)
print('Linked ' + str(out / 'uart_injection.elf'), flush=True)
