"""Evaluate ST Cloud QDQ model against locked AOI validation/test splits."""
from pathlib import Path
import sys, json, hashlib, collections
import numpy as np
import pandas as pd
import onnx
from onnx import numpy_helper
import onnxruntime as ort
HERE=Path('C:/Users/Admin/Desktop/AOI/model 2 training/retrain_20261101')
sys.path.insert(0,str(HERE))
from train import normalize_np, metrics
OUT=HERE/'quantized_validation'
MODEL=HERE/'model2_float_PerChannel_quant_calibration_data_npz_1.onnx'

def write(name,obj):
    (OUT/name).write_text(json.dumps(obj,indent=2,ensure_ascii=False,allow_nan=False),encoding='utf-8')

def main():
    OUT.mkdir(exist_ok=True)
    model=onnx.load(str(MODEL)); onnx.checker.check_model(model,full_check=True)
    tensors={t.name:numpy_helper.to_array(t) for t in model.graph.initializer}
    io_quant=[]
    for node in model.graph.node:
        if node.op_type=='QuantizeLinear' and node.input[0]=='input' or node.op_type=='DequantizeLinear' and 'output' in node.output:
            io_quant.append({'node':node.name,'op':node.op_type,
                'scale':tensors[node.input[1]].tolist(),'zero_point':tensors[node.input[2]].tolist(),
                'zero_point_dtype':str(tensors[node.input[2]].dtype)})
    opts=ort.SessionOptions(); opts.intra_op_num_threads=4; opts.inter_op_num_threads=1
    session=ort.InferenceSession(str(MODEL),sess_options=opts,providers=['CPUExecutionProvider'])
    d=pd.read_csv(HERE/'artifacts/annotations_audit.csv')
    cache=np.load(HERE/'artifacts/resized_rgb_cache.npy',mmap_mode='r')
    results={}; probs={}; dfs={}
    # The validation split determines thresholds; test is evaluated only afterwards.
    threshold=None
    for split in ['val','test']:
        df=d[d.split==split].reset_index(drop=True); ps=[]; logits=[]
        for i,row in enumerate(df.itertuples()):
            x=normalize_np(np.asarray(cache[[row.cache_index]]))
            out=session.run(['output'],{'input':x})[0]
            assert out.shape==(1,2) and np.isfinite(out).all()
            ex=np.exp(out-out.max(axis=1,keepdims=True)); ps.append(float((ex/ex.sum(1,keepdims=True))[0,1])); logits.append(out[0])
            if (i+1)%400==0: print(f'Quantized {split}: {i+1}/{len(df)}',flush=True)
        p=np.asarray(ps); y=df.target.to_numpy()
        if split=='val':
            table=pd.DataFrame([metrics(y,p,t) for t in np.unique(np.r_[.445,.5,np.linspace(.1,.9,161)])])
            table.drop(columns='confusion_matrix_good_ng').to_csv(OUT/'validation_thresholds.csv',index=False)
            best=table.sort_values(['balanced_accuracy','recall_ng','threshold'],ascending=[False,False,True]).iloc[0]
            threshold=float(best.threshold)
        df['p_ng']=p; df['prediction_selected']=np.where(p>=threshold,'ng','good')
        df.to_csv(OUT/f'{split}_predictions.csv',index=False,encoding='utf-8-sig')
        results[split]={'at_original_float_threshold_0_445':metrics(y,p,.445),
                        'at_default_0_5':metrics(y,p,.5),'at_quantized_validation_threshold':metrics(y,p,threshold)}
        fp=pd.read_csv(HERE/f'artifacts/{split}_predictions.csv')
        joined=df.merge(fp[['stem','pad_index','p_ng']],on=['stem','pad_index'],suffixes=('_quant','_float'),validate='one_to_one')
        difference=np.abs(joined.p_ng_quant-joined.p_ng_float)
        results[split]['vs_float']={'p_ng_mean_absolute_difference':float(difference.mean()),
            'p_ng_max_absolute_difference':float(difference.max()),
            'changed_decisions_at_float_threshold':int(((joined.p_ng_quant>=.445)!=(joined.p_ng_float>=.445)).sum())}
        probs[split]=p; dfs[split]=df
    report={'model':str(MODEL),'bytes':MODEL.stat().st_size,'sha256':hashlib.sha256(MODEL.read_bytes()).hexdigest(),
        'onnx_checker':'passed','input_shape':[1,3,128,128],'output_shape':[1,2],
        'nodes':dict(collections.Counter(n.op_type for n in model.graph.node)),
        'quantized_io_in_source_graph':io_quant,
        'selected_quantized_validation_threshold':threshold,
        'threshold_selection':'validation only, max balanced accuracy; tie higher NG recall then smaller threshold',
        'results':results,
        'scope':'ONNX Runtime CPU evaluation of ST QDQ graph, not yet generated C/NPU accuracy or performance',
        'runtime':ort.__version__}
    write('evaluation_quantized.json',report)
    test=dfs['test'].head(16)
    x=normalize_np(np.asarray(cache[test.cache_index.to_numpy()]))
    outputs=np.concatenate([session.run(['output'],{'input':a[None]})[0] for a in x])
    np.savez_compressed(OUT/'golden_quantized_io.npz',input=x,output=outputs)
    print(json.dumps(report,indent=2),flush=True)

if __name__=='__main__': main()
