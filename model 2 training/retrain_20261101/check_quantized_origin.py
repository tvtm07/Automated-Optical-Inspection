"""Confirm ST QDQ parameters correspond to this run's exported float weights."""
from pathlib import Path
import json, numpy as np, onnx
from onnx import numpy_helper
HERE=Path(__file__).resolve().parent
if HERE.name=='Temp': HERE=Path('C:/Users/Admin/Desktop/AOI/model 2 training/retrain_20261101')

def main():
    f=onnx.load(str(HERE/'artifacts/model2_float.onnx'))
    q=onnx.load(str(HERE/'model2_float_PerChannel_quant_calibration_data_npz_1.onnx'))
    ft={x.name:numpy_helper.to_array(x) for x in f.graph.initializer}
    qt={x.name:numpy_helper.to_array(x) for x in q.graph.initializer}
    results=[]
    for n in q.graph.node:
        if n.op_type!='DequantizeLinear' or not n.input[0].endswith('_quantized'): continue
        name=n.input[0][:-len('_quantized')]
        if name not in ft: continue
        w=ft[name]; codes=qt[n.input[0]]; scale=qt[n.input[1]]; zp=qt[n.input[2]]
        if scale.ndim==1:
            axis=next((a.i for a in n.attribute if a.name=='axis'),1)
            shape=[1]*w.ndim; shape[axis]=len(scale)
            scale=scale.reshape(shape); zp=zp.reshape(shape)
        info=np.iinfo(codes.dtype)
        # ORT per-channel INT8 symmetric quantization uses [-127,127].
        lo=-127 if codes.dtype==np.int8 and not np.any(zp) else info.min
        expected=np.clip(np.rint(w/scale)+zp,lo,info.max).astype(codes.dtype)
        delta=np.abs(expected.astype(np.int64)-codes.astype(np.int64))
        results.append({'tensor':name,'shape':list(w.shape),'dtype':str(codes.dtype),
            'elements':int(w.size),'equal_elements':int((delta==0).sum()),
            'max_quantized_code_difference':int(delta.max())})
    n=sum(r['elements'] for r in results); eq=sum(r['equal_elements'] for r in results)
    report={'comparison':'QDQ stored integer parameters vs quantization of the float model from this training run',
        'tensor_count':len(results),'total_parameters_checked':n,'exact_code_match_fraction':eq/n,
        'max_code_difference':max(r['max_quantized_code_difference'] for r in results),'tensors':results}
    assert n>650000 and eq/n>.999,'Quantized weights do not match this training run'
    (HERE/'quantized_validation/weight_origin_check.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
    print(json.dumps({k:v for k,v in report.items() if k!='tensors'},indent=2))

if __name__=='__main__': main()
