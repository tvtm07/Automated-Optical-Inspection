"""Run actual firmware Model 2 preprocessing/postprocessing against the locked dataset.
Requires the training Python environment and native MinGW GCC on the host PC.
No board is accessed. Outputs are source-QDQ references, not measured NPU results.
"""
from pathlib import Path
import ctypes, hashlib, json, shutil, subprocess, sys
import numpy as np
import pandas as pd
from PIL import Image
import onnxruntime as ort

SOURCE=Path(__file__).resolve().parents[1]
TRAINING=SOURCE.parent.parent.parent/'model 2 training/retrain_20261101'
sys.path.insert(0,str(TRAINING))
from train import resize_rgb, normalize_np, metrics
WORK=Path('D:/AOI_Training_Runtime/model2_integration_20261102/native_check')
OUT=SOURCE/'.uart_validation/model2_integration_20261102'
IN_SCALE=np.float32(.04116000607609749); IN_ZP=-52
OUT_SCALE=np.float32(.026362456381320953); OUT_ZP=-2
THRESHOLD=.72

def round_int8(x,scale,zp):
    return np.clip(np.rint(x/scale)+zp,-128,127).astype(np.int8)

def main():
    WORK.mkdir(parents=True,exist_ok=True); OUT.mkdir(parents=True,exist_ok=True)
    originals=[SOURCE/'Application/STM32N6570-DK/AOI/aoi_model2.c',
        SOURCE/'Application/STM32N6570-DK/AOI/aoi_model2.h',SOURCE/'Model/cls/aoi_model2_config.h']
    hashes={}
    for src in originals:
        dst=WORK/src.name; shutil.copy2(src,dst)
        digest=hashlib.sha256(src.read_bytes()).hexdigest()
        assert hashlib.sha256(dst.read_bytes()).hexdigest()==digest
        hashes[src.relative_to(SOURCE).as_posix()]=digest
    gcc=Path('C:/Program Files/CodeBlocks/MinGW/bin/gcc.exe')
    command=[str(gcc),'-std=c11','-O2','-shared','-Wl,--export-all-symbols','aoi_model2.c','-o','model2_preprocess.dll','-lm']
    subprocess.run(command,cwd=WORK,check=True,capture_output=True)
    lib=ctypes.CDLL(str(WORK/'model2_preprocess.dll'))
    u8=np.ctypeslib.ndpointer(dtype=np.uint8,ndim=3,flags='C_CONTIGUOUS')
    i8=np.ctypeslib.ndpointer(dtype=np.int8,ndim=3,flags='C_CONTIGUOUS')
    lib.aoi_m2_preprocess.argtypes=[u8,ctypes.c_int,ctypes.c_int,ctypes.c_int,ctypes.c_int,ctypes.c_int,i8]
    lib.aoi_m2_preprocess.restype=None
    lib.aoi_m2_p_ng.argtypes=[ctypes.POINTER(ctypes.c_int8)]; lib.aoi_m2_p_ng.restype=ctypes.c_float
    def preprocess(rgb):
        q=np.empty((3,128,128),np.int8)
        lib.aoi_m2_preprocess(rgb,rgb.shape[1],0,0,rgb.shape[1],rgb.shape[0],q)
        return q
    # Flat/empty crops must be all zero-point, not noise from unstable means.
    for value in [0,1,127,254,255]:
        assert np.all(preprocess(np.full((179,67,3),value,np.uint8))==IN_ZP)
    invalid=np.empty((3,128,128),np.int8)
    lib.aoi_m2_preprocess(np.zeros((8,8,3),np.uint8),8,0,0,0,8,invalid)
    assert np.all(invalid==IN_ZP)
    # The selected frame rect must remain bounded, including off-frame boxes.
    lib.aoi_m2_frame_rect.argtypes=[ctypes.c_float]*4+[ctypes.c_int]*4+[ctypes.POINTER(ctypes.c_int)]*4
    for box in [(-30,-30,30,30),(1700,240,1800,300),(100,80,165,260)]:
        x,y,w,h=(ctypes.c_int() for _ in range(4))
        lib.aoi_m2_frame_rect(*box,94,286,1920,1080,ctypes.byref(x),ctypes.byref(y),ctypes.byref(w),ctypes.byref(h))
        assert 0<=x.value<=1920 and 0<=y.value<=1080
        assert w.value>=0 and h.value>=0 and x.value+w.value<=1920 and y.value+h.value<=1080
    cfg=ort.SessionOptions(); cfg.intra_op_num_threads=4; cfg.inter_op_num_threads=1
    session=ort.InferenceSession(str(SOURCE/'Model/cls/model2_int8.onnx'),sess_options=cfg,providers=['CPUExecutionProvider'])
    audit=pd.read_csv(TRAINING/'artifacts/annotations_audit.csv')
    exact=0; total=0; worst=0; max_probability_delta=0.; max_post_error=0.; results={}; golden=[]
    for split in ['val','test']:
        df=audit[audit.split==split].reset_index(drop=True); ps=[]; original_p=[]; rows=[]
        previous=pd.read_csv(TRAINING/f'quantized_validation/{split}_predictions.csv')
        baseline={(r.stem,int(r.pad_index)):float(r.p_ng) for r in previous.itertuples()}
        for i,r in enumerate(df.itertuples()):
            with Image.open(TRAINING.parent/r.path) as im:
                rgb=np.ascontiguousarray(np.asarray(im.convert('RGB')))
                reference=normalize_np(resize_rgb(im)[None])
            q=preprocess(rgb); expected=round_int8(reference[0],IN_SCALE,IN_ZP)
            delta=np.abs(q.astype(np.int16)-expected.astype(np.int16))
            exact+=int((delta==0).sum()); total+=delta.size; worst=max(worst,int(delta.max()))
            if delta.max()>1: raise AssertionError(f'Preprocessing differs by >1 LSB: {r.path}')
            # Feed the exact C-produced integer input through the source QDQ graph.
            x=(q.astype(np.float32)-IN_ZP)*IN_SCALE
            logits=session.run(['output'],{'input':x[None]})[0]
            qo=round_int8(logits[0],OUT_SCALE,OUT_ZP)
            pc=float(lib.aoi_m2_p_ng(qo.ctypes.data_as(ctypes.POINTER(ctypes.c_int8))))
            lo=(qo.astype(np.float32)-OUT_ZP)*OUT_SCALE
            ex=np.exp(lo-lo.max()); pp=float(ex[1]/ex.sum())
            max_post_error=max(max_post_error,abs(pc-pp))
            p0=baseline[(r.stem,int(r.pad_index))]; original_p.append(p0); ps.append(pc)
            max_probability_delta=max(max_probability_delta,abs(pc-p0))
            rows.append({'stem':r.stem,'pad_index':int(r.pad_index),'target':int(r.target),
                'p_ng_C_input':pc,'p_ng_original_QDQ':p0,'decision_changed':(pc>=THRESHOLD)!=(p0>=THRESHOLD),
                'max_input_LSB_difference':int(delta.max())})
            if split=='test' and len(golden)<16: golden.append((q.copy(),qo.copy(),pc))
            if (i+1)%400==0: print(f'C integration {split}: {i+1}/{len(df)}',flush=True)
        pd.DataFrame(rows).to_csv(OUT/f'native_{split}_predictions.csv',index=False)
        results[split]={'metrics':metrics(df.target.to_numpy(),np.asarray(ps),THRESHOLD),
            'changed_decisions_vs_original_QDQ':int(sum(r['decision_changed'] for r in rows))}
    assert exact/total>.999,'Unexpected number of tensor differences'
    assert max_post_error<2e-6,'C dequantize/softmax is inconsistent'
    np.savez_compressed(OUT/'golden_model2_int8_io.npz',
        input=np.stack([a[0] for a in golden]),output=np.stack([a[1] for a in golden]),
        p_ng=np.asarray([a[2] for a in golden],np.float32))
    report={'passed':True,'source_sha256':hashes,'checked_crops':sum(len(audit[audit.split==s]) for s in ['val','test']),
        'max_input_difference_LSB':worst,'exact_input_elements_fraction':exact/total,
        'max_softmax_abs_error':max_post_error,'max_probability_difference_vs_original_QDQ':max_probability_delta,
        'threshold':THRESHOLD,'results':results,
        'scope':'Actual C pre/postprocessing + source QDQ reference on PC. Firmware builds separately. No NPU/board execution.'}
    (OUT/'native_validation.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
    print(json.dumps(report,indent=2),flush=True)

if __name__=='__main__': main()
