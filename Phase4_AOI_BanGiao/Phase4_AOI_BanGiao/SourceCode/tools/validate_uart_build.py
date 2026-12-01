"""Recompile changed firmware units and link against existing CubeIDE objects.

This is an incremental integration check, not a clean firmware build.
Run from SourceCode: python tools/validate_uart_build.py
"""
import pathlib
import shlex
import subprocess

root = pathlib.Path(__file__).resolve().parents[1]
build = root / "Application/STM32N6570-DK/STM32CubeIDE/Debug"
out = root / ".uart_validation"
out.mkdir(exist_ok=True)
gcc = next(pathlib.Path("C:/ST/STM32CubeIDE_2.0.0/STM32CubeIDE/plugins").glob(
    "**/arm-none-eabi-gcc.exe"))
replacements = {}
for group, name, source in [
    ("Application", "main", "Src/main.c"),
    ("Application", "aoi_capture", "Src/aoi_capture.c"),
    ("Application", "app_fuseprogramming", "Src/app_fuseprogramming.c"),
    ("Application", "stai_network_cls", "../../Model/cls/stai_network_cls.c"),
    ("Application", "stai_network", "../../Model/STM32N6570-DK/stai_network.c"),
    ("Application", "network", "../../Model/STM32N6570-DK/network.c"),
    ("Application", "network_cls", "../../Model/cls/network_cls.c"),
    ("Camera", "aoi_lcd", "Camera/aoi_lcd.c"),
    ("Camera", "ux_host_video", "Camera/ux_host_video.c"),
    ("Camera", "app_usbx_host", "Camera/app_usbx_host.c"),
    ("Application", "stm32n6xx_hal_uart_ex", "../../STM32Cube_FW_N6/Drivers/STM32N6xx_HAL_Driver/Src/stm32n6xx_hal_uart_ex.c"),
    ("AOI", "aoi_geometry", "AOI/aoi_geometry.c"),
    ("AOI", "aoi_model2", "AOI/aoi_model2.c"),
    ("Application", "stm32_lcd_ex", "Src/stm32_lcd_ex.c"),
    ("Application", "stm32n6xx_it", "Src/stm32n6xx_it.c"),
    ("Application", "syscalls", "Src/syscalls.c"),
    ("", "startup_stm32n657xx_fsbl", "../../STM32Cube_FW_N6/Drivers/CMSIS/Device/ST/STM32N6xx/Source/Templates/gcc/startup_stm32n657xx_fsbl.s"),
]:
    mk = (build / group / "subdir.mk").read_text()
    key = f"{group}/{name}.o" if group else f"{name}.o"
    template = key if key + ":" in mk else "Application/main.o"
    block = mk[mk.index(template + ":"):].splitlines()
    command = next(line.strip() for line in block[1:]
                   if line.strip().startswith("arm-none-eabi-gcc "))
    tokens = shlex.split(command)[1:]
    obj = out / f"{name}.o"
    for i, token in enumerate(tokens):
        if token == "$<":
            tokens[i] = str(root / "Application/STM32N6570-DK" / source)
        elif token == "$@":
            tokens[i] = str(obj)
        elif token.startswith("-MF"):
            tokens[i] = "-MF" + str(out / f"{name}.d")
        elif token.startswith("-MT"):
            tokens[i] = "-MT" + str(obj)
    subprocess.run([str(gcc)] + tokens, cwd=build, check=True)
    print(f"Compiled {name}", flush=True)
    replacements["./" + key] = str(obj)

objects = [replacements.get(x, x) for x in
           shlex.split((build / "objects.list").read_text())]
objects.append(str(out / "stm32n6xx_hal_uart_ex.o"))
args = [str(gcc), "-o", str(out / "uart_injection.elf"), *objects,
        "-mcpu=cortex-m55", "-T" + str(build.parent / "STM32N657xx.ld"),
        "--specs=nosys.specs", "-Wl,-Map=" + str(out / "uart_injection.map"),
        "-Wl,--gc-sections", "-static", "-Wl,--cmse-implib",
        "-Wl,--out-implib=" + str(out / "secure_nsclib.o"),
        "-L../../../../Middlewares/stedgeai-lib/Lib/GCC/ARMCortexM55",
        "-Wl,--no-warn-rwx-segments", "--specs=nano.specs", "-mfpu=fpv5-d16",
        "-mfloat-abi=hard", "-mthumb", "-u", "_printf_float",
        "-Wl,--start-group", "-l:NetworkRuntime1200_CM55_GCC.a", "-lc", "-lm", "-Wl,--end-group"]
response = out / "link.rsp"
response.write_text("\n".join('"' + arg.replace("\\", "/") + '"'
                              for arg in args[1:]), encoding="utf-8")
subprocess.run([str(gcc), "@" + str(response)], cwd=build, check=True)
print("Linked .uart_validation/uart_injection.elf")
