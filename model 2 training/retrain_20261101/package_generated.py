"""Copy exact ST package into the AOI delivery folder and cross-compile its sources."""
from pathlib import Path
import json, shutil, zipfile, hashlib, subprocess, re, zlib

ROOT=Path('C:/Users/Admin/Desktop/AOI/model 2 training/retrain_20261101')
RUN=Path('D:/AOI_Training_Runtime/model2_codegen/20261102_104253')
OUT=ROOT/'stedgeai_generated_20261102'
ARCHIVE='stai_4_1_0_20732_stm32n6_model2_int8.zip'
PROJECT=Path('C:/Users/Admin/Desktop/AOI/Phase4_AOI_BanGiao/Phase4_AOI_BanGiao/SourceCode')

def sha(p): return hashlib.sha256(p.read_bytes()).hexdigest()
def dump(name,obj): (OUT/name).write_text(json.dumps(obj,indent=2,ensure_ascii=False),encoding='utf-8')

def main():
    OUT.mkdir(exist_ok=True)
    for name in [ARCHIVE,'network_cls_generate_report.txt','network_cls_c_info.json']:
        shutil.copy2(RUN/'generated'/name,OUT/name)
    for name in ['generation_command.json','compiler_version.txt','generation.log']:
        shutil.copy2(RUN/name,OUT/name)
    pkg=OUT/'package'; pkg.mkdir(exist_ok=True)
    with zipfile.ZipFile(OUT/ARCHIVE) as z:
        assert z.testzip() is None
        for info in z.infolist():
            target=(pkg/info.filename).resolve()
            assert target==pkg.resolve() or pkg.resolve() in target.parents
        z.extractall(pkg)
    assert sha(OUT/ARCHIVE)==sha(RUN/'generated'/ARCHIVE)
    app=json.loads((pkg/'app_build_info.json').read_text(encoding='utf-8'))
    assert app['target']=='stm32n6npu'
    ii=app['inputs'][0]; oo=app['outputs'][0]
    assert ii['shape']==[1,3,128,128] and ii['size-bytes']==49152 and ii['data-format']['type']=='S8'
    assert oo['shape']==[1,2] and oo['size-bytes']==2 and oo['data-format']['type']=='S8'
    assert abs(ii['data-format']['scale'][0]-.04116000607609749)<1e-9 and ii['data-format']['zero']==[-52]
    assert abs(oo['data-format']['scale'][0]-.026362456381320953)<1e-9 and oo['data-format']['zero']==[-2]
    weights=pkg/'generated/network_cls_atonbuf.xSPI2.raw'
    assert weights.stat().st_size==696960
    build=OUT/'build_check'; build.mkdir(exist_ok=True)
    gcc=next(Path('C:/ST/STM32CubeIDE_2.0.0/STM32CubeIDE/plugins').glob('**/arm-none-eabi-gcc.exe'))
    includes=[pkg/'generated']+[pkg/p for p in app['include-dirs']]
    includes.extend([PROJECT/'STM32Cube_FW_N6/Drivers/CMSIS/Include',
        PROJECT/'STM32Cube_FW_N6/Drivers/CMSIS/Device/ST/STM32N6xx/Include',
        PROJECT/'STM32Cube_FW_N6/Drivers/STM32N6xx_HAL_Driver/Inc',
        PROJECT/'Application/STM32N6570-DK/Inc'])
    flags=['-mcpu=cortex-m55','-mthumb','-mfloat-abi=hard','-mcmse','-std=c11','-O2',
        '-ffunction-sections','-fdata-sections','-DSTM32N657xx','-DUSE_HAL_DRIVER']
    flags+=['-D'+x for x in app['c-defines']['common']]
    flags+=['-I'+str(p) for p in includes]
    results=[]; log=[]
    for name in app['c-files']:
        src=pkg/name
        obj=build/(name.replace('/','_')+'.o')
        command=[str(gcc),*flags,'-c',str(src),'-o',str(obj)]
        done=subprocess.run(command,capture_output=True,text=True,encoding='utf-8',errors='replace')
        results.append({'source':name,'returncode':done.returncode,'object_bytes':obj.stat().st_size if obj.exists() else 0})
        log.append('$ '+' '.join(command)+'\n'+done.stdout+done.stderr)
        print(('PASS ' if done.returncode==0 else 'FAIL ')+name,flush=True)
    (build/'compile.log').write_text('\n'.join(log),encoding='utf-8')
    dump('build_check/compile_results.json',{'compiler':str(gcc),'flags':flags,'results':results,
        'scope':'Compile each generated/runtime C unit for Cortex-M55; not a complete firmware link or board execution'})
    if any(r['returncode'] for r in results): raise RuntimeError('Cross-compilation failed; check build_check/compile.log')
    report=(OUT/'network_cls_generate_report.txt').read_text(encoding='utf-8')
    assert re.search(r'pure software.*?\s0\b',report) and re.search(r'pure hardware.*?\s54\b',report)
    summary={'status':'generated_and_all_C_units_cross_compiled','run_directory':str(RUN),
        'compiler':'ST Edge AI Core 4.1.0-20732 / STM32CubeAI 12.1.0-RC9 / Neural-ART 1.1.5-11',
        'source_onnx_sha256':sha(ROOT/'model2_float_PerChannel_quant_calibration_data_npz_1.onnx'),
        'package_sha256':sha(OUT/ARCHIVE),'input':ii,'output':oo,
        'weights_bytes':weights.stat().st_size,'weights_crc32':f'{zlib.crc32(weights.read_bytes())&0xffffffff:08X}',
        'mempools':app['mempool-files'],'compiled_C_units':len(results),'hardware_epochs':54,'software_epochs':0,
        'hardware_tested':False,'AOI_firmware_modified':False}
    dump('generation_summary.json',summary)
    readme=f'''# Model 2 — code C Neural-ART sinh local ngày 02/11/2026

**Sinh C thành công**, tương đương bước Download C Code trên web ST. Dùng đúng ONNX lượng tử hóa đã kiểm chứng của lần train 01/11/2026.

## File sử dụng

- `{ARCHIVE}`: gói ZIP gốc do ST tạo, đã kiểm tra CRC archive và giữ nguyên nội dung/chữ ký hash.
- `package/generated/`: `network_cls.c`, `network_cls.h`, `network_cls_ecblobs.h`, `stai_network_cls.c`, `stai_network_cls.h`, weights `network_cls_atonbuf.xSPI2.raw`.
- `package/runtime/`: headers, NPU runtime sources và thư viện GCC `NetworkRuntime1210_CM55_GCC.a` cùng phiên bản.
- `package/app_build_info.json`: danh sách C sources, include dirs, defines, libraries và memory mapping chính thức.
- `network_cls_generate_report.txt`, `network_cls_c_info.json`: báo cáo compiler.
- `generation_command.json`, `compiler_version.txt`, `generation.log`: lệnh và log thực tế.
- `build_check/`: log/result của kiểm tra cross-compile, không phải firmware đã link để nạp.

## Đặc tả đo từ generated files

- ST Edge AI Core 4.1.0-20732, STM32CubeAI 12.1.0-RC9, Neural-ART compiler 1.1.5-11.
- Target STM32N6 Neural-ART; tên model/API `network_cls`.
- Input **INT8 NCHW [1,3,128,128]**, 49.152 bytes, scale `0.04116000607609749`, zero point `-52`, alignment 32 bytes.
- Output **INT8 [1,2]**, 2 bytes, scale `0.026362456381320953`, zero point `-2`. Thứ tự logits GOOD, NG; dequantize rồi softmax để tính P(NG).
- Weights initializer: **696.960 bytes**; CRC32 `{summary['weights_crc32']}`.
- Activations: **262.144 bytes** trong npuRAM5, bao gồm input/output.
- Theo compiler: **54/54 epochs hardware/EC**, 0 software, 0 hybrid. Đây là báo cáo mapping, chưa phải benchmark tốc độ trên board.
- Đã cross-compile **{len(results)} C units** của gói (generated model và NPU runtime) bằng GCC ARM Cortex-M55 trong CubeIDE. Chưa link vào toàn firmware AOI và chưa chạy board.

## Memory mapping và tích hợp

Bản này sinh bằng memory pool mặc định STM32N6:

| Vùng | Địa chỉ bắt đầu | Dung lượng dùng |
|---|---|---:|
| npuRAM5, activations | `0x342E0000` | 262.144 B |
| octoFlash, weights | **`0x71000000`** | 696.960 B |

**Weights của bộ này được compiler gắn với 0x71000000. Firmware AOI hiện tại đang dùng Model 2 ở 0x70700000.** Không nạp initializer mới vào địa chỉ cũ rồi dùng code này. Khi tích hợp cần thống nhất memory pool/địa chỉ NOR, CRC/size, metadata I/O và runtime của cả hai model. Có thể sinh lại với pool riêng cho AOI; không tự sửa literal địa chỉ trong generated C.

Firmware hiện tại dùng thư viện `NetworkRuntime1200_CM55_GCC.a`; gói mới cung cấp `NetworkRuntime1210_CM55_GCC.a`. Cần kiểm tra tương thích của Model 1 và Model 2 khi nâng runtime; không trộn tùy ý headers/libraries giữa hai bản.

Giữ tiền xử lý per-crop RGB mean/std như lần train, không đổi sang ImageNet normalization. Ngưỡng float 0.445 không còn cho cùng kết quả sau PTQ; xem `../quantized_validation/BAO_CAO_INT8.md` và đo lại generated C/NPU trước khi chọn ngưỡng sản xuất.

Chưa sửa source firmware, chưa ghi NOR/OTP, chưa nạp board trong bước sinh code này.

## Công cụ đã cài và chạy lại

Compiler: `D:\\STEdgeAI\\4.1\\Utilities\\windows\\stedgeai.exe`.

```powershell
powershell -ExecutionPolicy Bypass -File ..\\generate_model2_c.ps1 -Compiler 'D:\\STEdgeAI\\4.1\\Utilities\\windows\\stedgeai.exe'
```

Script tạo một thư mục lần chạy mới trong `D:\\AOI_Training_Runtime\\model2_codegen`, kiểm tra SHA256 của model trước khi sinh. Không sửa bản gốc ZIP/C/header đã sinh. Cài tại đường dẫn ngắn vì launcher ST từ chối đường dẫn quá dài trên máy hiện tại; không thay Registry LongPathsEnabled.
'''
    (OUT/'README.md').write_text(readme,encoding='utf-8')
    files=[p for p in OUT.rglob('*') if p.is_file() and 'build_check' not in p.relative_to(OUT).parts and p.name!='manifest.json']
    dump('manifest.json',{p.relative_to(OUT).as_posix():{'bytes':p.stat().st_size,'sha256':sha(p)} for p in files})
    print(json.dumps(summary,indent=2),flush=True)

if __name__=='__main__': main()
