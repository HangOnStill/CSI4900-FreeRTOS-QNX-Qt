"""Build/link clean STM32 firmware profiles without CubeIDE or generated objects.
Usage: python tools/build_arm_profiles.py --toolchain-bin PATH --out PATH
"""
import argparse,concurrent.futures,pathlib,shlex,subprocess
P=argparse.ArgumentParser()
P.add_argument("--toolchain-bin",required=True,type=pathlib.Path)
P.add_argument("--out",required=True,type=pathlib.Path)
P.add_argument("--profiles",nargs="+",type=int,choices=range(4),default=list(range(4)))
a=P.parse_args()
src=pathlib.Path(__file__).resolve().parents[2]/"CSI4911"
gcc=a.toolchain_bin.resolve()/("arm-none-eabi-gcc.exe" if __import__("os").name=="nt" else "arm-none-eabi-gcc")
size=gcc.with_name(gcc.name.replace("gcc","size"))
includes=["Core/Inc","Drivers/STM32L5xx_HAL_Driver/Inc","Drivers/STM32L5xx_HAL_Driver/Inc/Legacy","Middlewares/Third_Party/FreeRTOS/Source/include","Middlewares/Third_Party/FreeRTOS/Source/CMSIS_RTOS_V2","Middlewares/Third_Party/FreeRTOS/Source/portable/GCC/ARM_CM33_NTZ/non_secure","Drivers/CMSIS/RTOS2/Include","Drivers/CMSIS/Device/ST/STM32L5xx/Include","Drivers/CMSIS/Include"]
common=["-mcpu=cortex-m33","-mfpu=fpv5-sp-d16","-mfloat-abi=hard","-mthumb"]
objs=[x.strip('"').removeprefix("./") for x in shlex.split((src/"Debug/objects.list").read_text(),posix=True)]
for profile in a.profiles:
    out=(a.out/f"C{profile}").resolve();out.mkdir(parents=True,exist_ok=True)
    def compile_one(rel):
        p=src/rel
        c=next((p.with_suffix(ext) for ext in (".c",".s",".S") if p.with_suffix(ext).is_file()),None)
        if c is None:raise RuntimeError(p)
        target=out/rel;target.parent.mkdir(parents=True,exist_ok=True)
        args=[str(gcc),*common,"-DDEBUG","-DUSE_HAL_DRIVER","-DSTM32L552xx",f"-DCSI4900_TRACE_PROFILE={profile}","-O0","-ffunction-sections","-fdata-sections","-Wall","--specs=nano.specs"]
        args+=["-std=gnu11"] if c.suffix==".c" else ["-x","assembler-with-cpp"]
        args += [f"-I{src/i}" for i in includes]+["-c",str(c),"-o",str(target)]
        r=subprocess.run(args,capture_output=True,text=True);return rel,r.returncode,r.stdout+r.stderr
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool: results=list(pool.map(compile_one,objs))
    (out/"compile.log").write_text("\n".join(f"{p}: {rc}\n{s}" for p,rc,s in results),encoding="utf-8")
    if any(rc for _,rc,_ in results):raise SystemExit(f"C{profile} failed; see {out/'compile.log'}")
    elf=out/"CSI4911.elf"
    cmd=[str(gcc),*common,"-T",str(src/"STM32L552ZETXQ_FLASH.ld"),"--specs=nosys.specs","--specs=nano.specs","-Wl,--gc-sections","-static","-Wl,-Map="+str(out/"CSI4911.map"),"-o",str(elf),*[str(out/p) for p in objs],"-Wl,--start-group","-lc","-lm","-Wl,--end-group"]
    r=subprocess.run(cmd,capture_output=True,text=True);(out/"link.log").write_text(r.stdout+r.stderr,encoding="utf-8")
    if r.returncode:raise SystemExit(f"C{profile} link failed; see {out/'link.log'}")
    print(f"C{profile}: {len(results)}/{len(results)} compiled; link PASS; not flashed",flush=True)
    subprocess.run([str(size),str(elf)],check=True)
