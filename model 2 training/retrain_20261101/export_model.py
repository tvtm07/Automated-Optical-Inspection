"""Export and held-out evaluation. Invoked only after training/selection ends."""
from pathlib import Path
import json, collections, subprocess, sys
import numpy as np
import pandas as pd
import torch
import timm
from sklearn.metrics import roc_curve
from train import (OUT, ROOT, MODEL, SEED, sha256, dump, normalize_np, normalize_torch,
                   make_loader, predict, metrics, seed_all, montage)

def clustered_ci(df,p,threshold,n_boot=1000):
    rng=np.random.default_rng(SEED+91)
    groups=[g.index.to_numpy() for _,g in df.reset_index(drop=True).groupby('group')]
    y=df.target.to_numpy(); bacc=[]; ngrec=[]
    for _ in range(n_boot):
        ids=np.concatenate([groups[i] for i in rng.integers(0,len(groups),len(groups))])
        if len(np.unique(y[ids]))<2: continue
        pred=p[ids]>=threshold
        r0=np.mean(~pred[y[ids]==0]); r1=np.mean(pred[y[ids]==1])
        bacc.append((r0+r1)/2); ngrec.append(r1)
    return {'method':'1000 bootstrap resamples over original-image groups; percentile 95% CI; fixed selected model',
        'balanced_accuracy_95ci':np.quantile(bacc,[.025,.975]).tolist(),
        'ng_recall_95ci':np.quantile(ngrec,[.025,.975]).tolist()}

def plots(history,test,p,report):
    import matplotlib
    matplotlib.use('Agg')
    import matplotlib.pyplot as plt
    fig,ax=plt.subplots(1,3,figsize=(14,4))
    ax[0].plot(history.epoch,history.train_loss,label='train weighted/augmented')
    ax[0].plot(history.epoch,history.val_ce,label='validation CE')
    ax[0].set(xlabel='Epoch',ylabel='Loss'); ax[0].legend(fontsize=7)
    ax[1].plot(history.epoch,history.val_balanced_accuracy,label='Validation balanced accuracy')
    ax[1].plot(history.epoch,history.val_auc,label='Validation ROC-AUC'); ax[1].legend(fontsize=7); ax[1].set_ylim(0,1)
    fpr,tpr,_=roc_curve(test.target,p)
    ax[2].plot(fpr,tpr,label=f"Test AUC={report['test_default_0_5']['roc_auc']:.4f}")
    ax[2].plot([0,1],[0,1],'--',color='gray')
    ax[2].set(xlabel='GOOD falsely rejected',ylabel='NG detected'); ax[2].legend(fontsize=8)
    fig.tight_layout(); fig.savefig(OUT/'training_and_roc.png',dpi=180); plt.close(fig)
    cm=np.array(report['test_selected_threshold']['confusion_matrix_good_ng'])
    fig,ax=plt.subplots(figsize=(4.5,4)); ax.imshow(cm,cmap='Blues')
    for i in range(2):
        for j in range(2): ax.text(j,i,str(cm[i,j]),ha='center',va='center',color='white' if cm[i,j]>cm.max()/2 else 'black',fontsize=16)
    ax.set(xticks=[0,1],yticks=[0,1],xticklabels=['GOOD','NG'],yticklabels=['GOOD','NG'],
           xlabel='Predicted',ylabel='True majority label',title=f"Held-out test, threshold={report['selected_threshold']:.3f}")
    fig.tight_layout(); fig.savefig(OUT/'confusion_matrix.png',dpi=180); plt.close(fig)

def export_evaluate(args):
    import onnx
    import onnxruntime as ort
    seed_all(SEED)
    d=pd.read_csv(OUT/'annotations_audit.csv'); cache=np.load(OUT/'resized_rgb_cache.npy',mmap_mode='r')
    model=timm.create_model(MODEL,pretrained=False,num_classes=2,drop_rate=.2)
    model.load_state_dict(torch.load(OUT/'model2_best_state_dict.pt',map_location='cpu',weights_only=True),strict=True)
    model.eval()
    dummy=torch.from_numpy(normalize_np(np.asarray(cache[[0]])))
    torch.onnx.export(model,dummy,str(OUT/'model2_float.onnx'),input_names=['input'],output_names=['output'],
        opset_version=13,dynamo=False,do_constant_folding=True,export_params=True)
    proto=onnx.load(str(OUT/'model2_float.onnx')); onnx.checker.check_model(proto,full_check=True)
    assert [a.dim_value for a in proto.graph.input[0].type.tensor_type.shape.dim]==[1,3,128,128]
    assert [a.dim_value for a in proto.graph.output[0].type.tensor_type.shape.dim]==[1,2]
    assert all(t.data_location!=onnx.TensorProto.EXTERNAL for t in proto.graph.initializer)
    opts=ort.SessionOptions(); opts.intra_op_num_threads=4; opts.inter_op_num_threads=1
    session=ort.InferenceSession(str(OUT/'model2_float.onnx'),sess_options=opts,providers=['CPUExecutionProvider'])
    va=d[d.split=='val'].reset_index(drop=True); te=d[d.split=='test'].reset_index(drop=True)
    yv,pv,v_ce=predict(model,make_loader(va,cache,False,args.batch_size),torch.device('cpu'))
    candidates=np.unique(np.r_[.5,np.linspace(.1,.9,161)])
    thresholds=pd.DataFrame([metrics(yv,pv,t) for t in candidates]).drop(columns='confusion_matrix_good_ng')
    thresholds.to_csv(OUT/'validation_thresholds.csv',index=False)
    best=thresholds.sort_values(['balanced_accuracy','recall_ng','threshold'],ascending=[False,False,True]).iloc[0]
    threshold=float(best.threshold)
    sensitive=thresholds[thresholds.recall_ng>=.95].sort_values(['recall_good','recall_ng','threshold'],ascending=[False,False,False])
    safe_thr=float(sensitive.iloc[0].threshold) if len(sensitive) else None
    # Held-out test first accessed for inference after model and thresholds are frozen.
    yt,pt,t_ce=predict(model,make_loader(te,cache,False,args.batch_size),torch.device('cpu'))
    ort_maxerr=0.; ort_sum=0.; ort_n=0; disagree=0
    for name,frame,reference in [('val',va,pv),('test',te,pt)]:
        po=[]
        for i,r in enumerate(frame.itertuples()):
            x=normalize_np(np.asarray(cache[[r.cache_index]]))
            o=session.run(['output'],{'input':x})[0]
            with torch.inference_mode(): q=model(torch.from_numpy(x)).numpy()
            err=np.abs(o-q); ort_maxerr=max(ort_maxerr,float(err.max())); ort_sum+=float(err.sum()); ort_n+=err.size
            ex=np.exp(o-o.max(axis=1,keepdims=True)); p=float((ex/ex.sum(axis=1,keepdims=True))[0,1]); po.append(p)
            if (i+1)%400==0: print(f'ONNX/PyTorch check {name}: {i+1}/{len(frame)}',flush=True)
        po=np.asarray(po); disagree+=int(((po>=threshold)!=(reference>=threshold)).sum())
        assert np.max(np.abs(po-reference))<1e-4, 'ONNX probabilities differ from PyTorch'
        pred=frame.copy(); pred['p_ng']=po; pred['prediction_0_5']=np.where(po>=.5,'ng','good')
        pred['prediction_selected']=np.where(po>=threshold,'ng','good'); pred['correct_selected']=pred.prediction_selected==pred.label
        pred.to_csv(OUT/f'{name}_predictions.csv',index=False,encoding='utf-8-sig')
        if name=='test': test_pred=pred
    if ort_maxerr>2e-4 or disagree: raise AssertionError(f'ONNX parity failure: maxdiff={ort_maxerr}, decisions={disagree}')
    report={'selected_threshold':threshold,'threshold_selection':'max validation balanced accuracy; tie higher NG recall; no test tuning',
        'validation_default_0_5':metrics(yv,pv,.5),'validation_selected_threshold':metrics(yv,pv,threshold),
        'test_default_0_5':metrics(yt,pt,.5),'test_selected_threshold':metrics(yt,pt,threshold),
        'test_unanimous_only':metrics(yt[te.vote_count==3],pt[te.vote_count==3],threshold),
        'test_majority_2_of_3_only':metrics(yt[te.vote_count==2],pt[te.vote_count==2],threshold),
        'validation_ce':v_ce,'test_ce':t_ce,
        'onnx_parity':{'logit_max_abs_error':ort_maxerr,'logit_mean_abs_error':ort_sum/ort_n,
            'checked_n':len(va)+len(te),'decision_disagreements':disagree,'opset':13,'static_input':[1,3,128,128],
            'inline_weights':True,'node_types':dict(collections.Counter(n.op_type for n in proto.graph.node))},
        'clustered_test_uncertainty':clustered_ci(te,pt,threshold),
        'high_sensitivity_threshold_from_validation':safe_thr,
        'test_at_high_sensitivity_threshold':metrics(yt,pt,safe_thr) if safe_thr is not None else None}
    dump('evaluation.json',report)
    # Calibration is balanced, diverse across training frames, and augmentation-free.
    train_df=d[d.split=='train']; rng=np.random.default_rng(SEED+7); chosen=[]
    per_class=min(128,int(train_df.groupby('target').size().min()))
    for c in [0,1]:
        pools=[list(rng.permutation(g.index.to_numpy())) for _,g in train_df[train_df.target==c].groupby('stem')]
        rng.shuffle(pools); count=0
        while count<per_class:
            for pool in pools:
                if pool and count<per_class: chosen.append(pool.pop()); count+=1
    rng.shuffle(chosen); cal=d.loc[chosen].reset_index(drop=True)
    assert set(cal.split)=={'train'} and not set(cal.stem)&set(te.stem) and not set(cal.stem)&set(va.stem)
    xc=normalize_np(np.asarray(cache[cal.cache_index.to_numpy()])); yc=np.eye(2,dtype=np.float32)[cal.target.to_numpy()]
    # ST Cloud's documented x_test/y_test format; y_test is one-hot.
    np.savez_compressed(OUT/'calibration_data.npz',x_test=xc,y_test=yc)
    np.savez_compressed(OUT/'calibration_input_only.npz',input=xc)
    cal.to_csv(OUT/'calibration_manifest.csv',index=False,encoding='utf-8-sig')
    vsmall=test_pred.groupby('target',group_keys=False).sample(n=32,random_state=SEED)
    xv=normalize_np(np.asarray(cache[vsmall.cache_index.to_numpy()])); ys=np.eye(2,dtype=np.float32)[vsmall.target.to_numpy()]
    np.savez_compressed(OUT/'validation_test_64.npz',x_test=xv,y_test=ys)
    xt=normalize_np(np.asarray(cache[te.cache_index.to_numpy()]))
    np.savez_compressed(OUT/'test_data.npz',x_test=xt,y_test=np.eye(2,dtype=np.float32)[te.target.to_numpy()])
    del xt
    gold=normalize_np(np.asarray(cache[te.head(16).cache_index.to_numpy()]))
    gout=np.concatenate([session.run(['output'],{'input':x[None]})[0] for x in gold])
    np.savez_compressed(OUT/'golden_io.npz',input=gold,output=gout)
    dump('calibration_info.json',{'samples':len(cal),'class_counts':cal.label.value_counts().to_dict(),
        'unique_frames':cal.stem.nunique(),'source_split':'train only, no augmentation',
        'npz_keys':['x_test','y_test'],'input_shape':list(xc.shape),'dtype':str(xc.dtype),
        'min':float(xc.min()),'max':float(xc.max()),'finite':bool(np.isfinite(xc).all()),
        'validation_npz':'validation_test_64.npz is held-out diagnostic data, not calibration data'})
    with np.load(OUT/'calibration_data.npz',allow_pickle=False) as z:
        assert z['x_test'].dtype==np.float32 and z['x_test'].shape==(len(cal),3,128,128)
        assert np.isfinite(z['x_test']).all() and z['y_test'].shape==(len(cal),2)
    expected=normalize_np(np.asarray(cache[:8])); actual=normalize_torch(torch.from_numpy(np.asarray(cache[:8]).copy())).numpy()
    assert np.allclose(actual,expected,atol=1e-4,rtol=1e-5)
    assert np.array_equal(normalize_np(np.zeros((1,128,128,3),np.uint8)),np.zeros((1,3,128,128),np.float32))
    montage(test_pred[~test_pred.correct_selected].sort_values('p_ng',ascending=False),'test_errors.jpg','Held-out mistakes: true majority label, P(NG)',80)
    montage(test_pred[test_pred.target.eq(1)&test_pred.prediction_selected.eq('good')].sort_values('p_ng'),'false_accepts_ng_as_good.jpg','Priority review: actual NG classified GOOD',80)
    plots(pd.read_csv(OUT/'history.csv'),te,pt,report)
    dump('deployment_contract.json',{'architecture':MODEL,'input_name':'input','input_shape':[1,3,128,128],
        'input_float_type':'float32','layout':'NCHW','color':'RGB',
        'resize':'half-pixel bilinear, edge-clamped, rounded to uint8 as firmware aoi_model2.c',
        'normalization':'per-image per-channel population (x/255-mean)/max(std,0.001); NOT ImageNet mean/std',
        'output_name':'output','output_shape':[1,2],'output_semantics':['GOOD logit','NG logit'],
        'p_ng':'exp(logit_ng-max)/(exp(logit_good-max)+exp(logit_ng-max))',
        'decision_threshold_float':threshold,'default_threshold':.5,
        'quantization':'Read input/output scales and zero points from NEW ST-generated metadata; do not reuse old constants. Revalidate threshold after INT8 conversion.',
        'firmware_changes_required_after_quantization':['replace generated Model2 C/header and weights together','update IN_SCALE, IN_ZP, OUT_SCALE, OUT_ZP in aoi_model2.c','update Model2 CRC/byte-size checks in main.c','revalidate decision threshold on held-out data and board'],
        'firmware_status':'Existing source and flashed board were not modified by this training pipeline'})
    result=subprocess.run([sys.executable,'-m','pip','freeze'],capture_output=True,text=True,encoding='utf-8')
    (OUT/'requirements-lock.txt').write_text(result.stdout,encoding='utf-8')
    files=['model2_float.onnx','model2_best_state_dict.pt','model2_checkpoint.pt','calibration_data.npz',
           'calibration_input_only.npz','test_data.npz','validation_test_64.npz','golden_io.npz','annotations_audit.csv',
           'train.csv','val.csv','test.csv','evaluation.json','deployment_contract.json','training_config.json']
    dump('artifact_manifest.json',{f:{'bytes':(OUT/f).stat().st_size,'sha256':sha256(OUT/f)} for f in files})
    print('EXPORT/EVALUATION COMPLETE',json.dumps(report,indent=2),flush=True)
