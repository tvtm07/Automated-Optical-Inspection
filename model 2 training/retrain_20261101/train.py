"""Audited MobileNetV2-0.5 pad GOOD/NG training. Original data remain untouched.
Run: python train.py [--prepare-only | --export-only] [--epochs 40].
"""
from __future__ import annotations
import argparse, collections, hashlib, json, math, random, sys, time
from datetime import datetime, timezone
from pathlib import Path
import numpy as np
import pandas as pd
from PIL import Image, ImageOps, ImageDraw
import torch
import torch.nn.functional as F
from torch.utils.data import Dataset, DataLoader
import timm
from sklearn.model_selection import StratifiedGroupKFold
from sklearn.metrics import (accuracy_score, balanced_accuracy_score, confusion_matrix,
    precision_recall_fscore_support, roc_auc_score, average_precision_score, cohen_kappa_score)

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
OUT = HERE / 'artifacts'
MODEL = 'mobilenetv2_050.lamb_in1k'
SIZE, SEED = 128, 42
CLASS_NAMES = ['good', 'ng']
PRETRAINED = Path.home()/'.cache/huggingface/hub/models--timm--mobilenetv2_050.lamb_in1k/snapshots/8990230b131c231ad38b217b23cf9d2e7e70e8d0/model.safetensors'

def sha256(p):
    h = hashlib.sha256()
    with open(p, 'rb') as f:
        for b in iter(lambda: f.read(1024*1024), b''): h.update(b)
    return h.hexdigest()

def dump(name, obj):
    (OUT/name).write_text(json.dumps(obj, ensure_ascii=False, indent=2, allow_nan=False), encoding='utf-8')

def resize_rgb(image):
    """Half-pixel bilinear, edge clamp, uint8 round-half-up, as aoi_model2.c."""
    a = np.asarray(ImageOps.exif_transpose(image).convert('RGB'), dtype=np.uint8)
    h, w = a.shape[:2]
    fy = np.maximum((np.arange(SIZE,dtype=np.float32)+np.float32(.5))*np.float32(h/SIZE)-np.float32(.5),0)
    fx = np.maximum((np.arange(SIZE,dtype=np.float32)+np.float32(.5))*np.float32(w/SIZE)-np.float32(.5),0)
    y0 = np.minimum(fy.astype(np.int32),h-1); x0 = np.minimum(fx.astype(np.int32),w-1)
    y1 = np.minimum(y0+1,h-1); x1 = np.minimum(x0+1,w-1)
    wy = (fy-y0).astype(np.float32)[:,None,None]; wx = (fx-x0).astype(np.float32)[None,:,None]
    p00 = a[y0[:,None],x0[None,:]].astype(np.float32)
    p01 = a[y0[:,None],x1[None,:]].astype(np.float32)
    p10 = a[y1[:,None],x0[None,:]].astype(np.float32)
    p11 = a[y1[:,None],x1[None,:]].astype(np.float32)
    top = p00+wx*(p01-p00); bot = p10+wx*(p11-p10)
    return np.clip(top+wy*(bot-top)+np.float32(.5),0,255).astype(np.uint8)

def normalize_np(rgb):
    # Make each channel contiguous before reduction: NumPy otherwise sums the
    # interleaved, strided image with substantially larger float32 roundoff.
    x = np.ascontiguousarray(rgb.transpose(0,3,1,2),dtype=np.float32)*np.float32(1/255)
    mean = x.mean(axis=(2,3),keepdims=True)
    sd = np.sqrt(np.mean((x-mean)**2,axis=(2,3),keepdims=True))
    return np.ascontiguousarray((x-mean)/np.maximum(sd,np.float32(.001)),dtype=np.float32)

def normalize_torch(rgb, augment=False):
    x = rgb.permute(0,3,1,2).float().div_(255.)
    if augment:
        flip = torch.rand(len(x),device=x.device)<.5
        x[flip] = x[flip].flip(-1)
        use = (torch.rand(len(x),device=x.device)<.5).float()
        angle = (torch.rand(len(x),device=x.device)-.5)*math.radians(4)*use
        scale = 1+(torch.rand(len(x),device=x.device)-.5)*.06*use
        tx = (torch.rand(len(x),device=x.device)-.5)*.04*use
        ty = (torch.rand(len(x),device=x.device)-.5)*.04*use
        theta = torch.zeros((len(x),2,3),device=x.device)
        theta[:,0,0] = torch.cos(angle)*scale; theta[:,0,1] = -torch.sin(angle)*scale
        theta[:,1,0] = torch.sin(angle)*scale; theta[:,1,1] = torch.cos(angle)*scale
        theta[:,0,2] = tx; theta[:,1,2] = ty
        x = F.grid_sample(x,F.affine_grid(theta,x.size(),align_corners=False),
                          mode='bilinear',padding_mode='border',align_corners=False)
        x = x.mul(255).add(.5).floor().clamp_(0,255).div_(255)
    mean = x.mean((2,3),keepdim=True)
    sd = ((x-mean).square().mean((2,3),keepdim=True)).sqrt().clamp_min_(.001)
    return (x-mean)/sd

class PadData(Dataset):
    def __init__(self, df, cache):
        self.indices = df.cache_index.to_numpy(dtype=np.int64)
        self.labels = df.target.to_numpy(dtype=np.int64)
        self.weights = np.where(df.vote_count.to_numpy()==3,1.,.75).astype(np.float32)
        self.cache = cache
    def __len__(self): return len(self.indices)
    def __getitem__(self, i):
        return torch.from_numpy(self.cache[self.indices[i]].copy()),int(self.labels[i]),float(self.weights[i])

def make_loader(df, cache, train=False, batch=64):
    return DataLoader(PadData(df,cache),batch_size=batch,shuffle=train,num_workers=0,
                      pin_memory=torch.cuda.is_available(),generator=torch.Generator().manual_seed(SEED))

def montage(df, name, title, n=60):
    rows = df.head(n)
    if len(rows)==0: return
    cols=10; cellw=110; cellh=175
    sheet=Image.new('RGB',(cols*cellw,36+math.ceil(len(rows)/cols)*cellh),'#202020')
    draw=ImageDraw.Draw(sheet); draw.text((8,10),title,fill='white')
    for i,(_,r) in enumerate(rows.iterrows()):
        x=(i%cols)*cellw; y=36+(i//cols)*cellh
        with Image.open(ROOT/r.path) as im:
            im=im.convert('RGB'); im.thumbnail((100,130)); sheet.paste(im,(x+(100-im.width)//2,y))
        draw.text((x+2,y+132),f'{r.stem} p{int(r.pad_index):02d}',fill='white')
        text=str(r.get('label','?'))+' '+str(r.get('votes',''))
        if 'p_ng' in r.index: text=f'{r.label} Png={r.p_ng:.2f}'
        draw.text((x+2,y+147),text,fill='#60ff60' if r.get('label')=='good' else '#ff8080')
    sheet.save(OUT/name)

def prepare():
    OUT.mkdir(parents=True,exist_ok=True)
    sources=[]; frames=[]
    for i in (1,2,3):
        p=ROOT/f'nhan_nguoi{i}.csv'
        d=pd.read_csv(p,dtype={'stem':str,'pad_index':int,'path':str,'label':str})
        if d.duplicated(['stem','pad_index']).any(): raise ValueError(f'Duplicate annotation keys: {p}')
        d['label']=d.label.fillna('').str.strip().str.lower()
        d['path']=d.path.str.replace('\\','/',regex=False)
        if (d.path.str.startswith('/')|d.path.str.contains('..',regex=False)).any(): raise ValueError('Unsafe image path')
        sources.append({'file':p.name,'sha256':sha256(p),'n':len(d),'labels':d.label.value_counts().to_dict()})
        frames.append(d.set_index(['stem','pad_index']).sort_index())
    if any(not frames[0].index.equals(f.index) for f in frames[1:]): raise ValueError('Annotators have different keys')
    if any(not frames[0].path.equals(f.path) for f in frames[1:]): raise ValueError('Path disagreement')
    d=frames[0][['path']].reset_index()
    for i,f in enumerate(frames,1): d[f'label_{i}']=f.label.to_numpy()
    results=[]
    for row in d.itertuples():
        votes=[row.label_1,row.label_2,row.label_3]
        counts=collections.Counter(x for x in votes if x in CLASS_NAMES)
        best,num=counts.most_common(1)[0] if counts else ('review',0)
        label=best if num>=2 else 'review'
        results.append((label,num,'unanimous' if num==3 else ('majority' if num==2 else 'excluded'),'/'.join(votes)))
    d[['label','vote_count','consensus','votes']]=pd.DataFrame(results,index=d.index)
    d['target']=d.label.map({'good':0,'ng':1}).fillna(-1).astype(int)
    print('Auditing all images and generating firmware-compatible RGB cache...',flush=True)
    cache=np.lib.format.open_memmap(OUT/'resized_rgb_cache.npy',mode='w+',dtype=np.uint8,shape=(len(d),SIZE,SIZE,3))
    hashes=[]; decoded=[]; sizes=[]
    for i,r in enumerate(d.itertuples()):
        p=(ROOT/r.path).resolve()
        if ROOT.resolve() not in p.parents: raise ValueError('Image escaped dataset directory')
        with Image.open(p) as im:
            im.load(); sizes.append(im.size)
            if im.width<8 or im.height<8: raise ValueError(f'Too small image {p}')
            arr=np.asarray(ImageOps.exif_transpose(im).convert('RGB'))
            decoded.append(hashlib.sha256(np.asarray(arr.shape,dtype=np.int32).tobytes()+arr.tobytes()).hexdigest())
            cache[i]=resize_rgb(im)
        hashes.append(sha256(p))
        if (i+1)%1000==0: print(f'  checked {i+1}/{len(d)}',flush=True)
    cache.flush(); del cache
    d['cache_index']=np.arange(len(d)); d['sha256']=hashes; d['decoded_sha256']=decoded
    d['width']=[s[0] for s in sizes]; d['height']=[s[1] for s in sizes]
    parent={s:s for s in d.stem.unique()}
    def find(s):
        while parent[s]!=s: parent[s]=parent[parent[s]]; s=parent[s]
        return s
    def union(a,b):
        a,b=find(a),find(b)
        if a!=b: parent[max(a,b)]=min(a,b)
    for _,g in d[d.duplicated('decoded_sha256',keep=False)].groupby('decoded_sha256'):
        stems=g.stem.unique()
        for s in stems[1:]: union(stems[0],s)
    d['group']=d.stem.map(find)
    d['duplicate_action']='none'
    for _,g in d[d.target>=0].groupby('decoded_sha256'):
        if len(g)<2: continue
        if g.target.nunique()>1:
            d.loc[g.index,['target','label','consensus','duplicate_action']]=[-1,'review','excluded','conflicting_duplicate']
        else: d.loc[g.index[1:],['target','consensus','duplicate_action']]=[-1,'excluded','duplicate_removed']
    clean=d[d.target>=0].copy()
    # User answered no to repeated specimen/session. All pads of a frame stay together.
    sgkf=StratifiedGroupKFold(n_splits=7,shuffle=True,random_state=SEED)
    folds=np.full(len(clean),-1,dtype=int)
    for fold,(_,ids) in enumerate(sgkf.split(clean,clean.target,clean.group)): folds[ids]=fold
    clean['fold']=folds
    clean['split']=np.where(folds==0,'test',np.where(folds==1,'val','train'))
    d['split']='excluded'; d['fold']=-1
    d.loc[clean.index,['split','fold']]=clean[['split','fold']]
    for a,b in [('train','val'),('train','test'),('val','test')]:
        aa=d[d.split==a]; bb=d[d.split==b]
        assert not set(aa.group)&set(bb.group)
        assert not set(aa.decoded_sha256)&set(bb.decoded_sha256)
    for split in ['train','val','test']:
        sub=d[d.split==split]; assert set(sub.target)=={0,1}
        sub.to_csv(OUT/f'{split}.csv',index=False,encoding='utf-8-sig')
    d.to_csv(OUT/'annotations_audit.csv',index=False,encoding='utf-8-sig')
    d[d.consensus!='unanimous'].to_csv(OUT/'labels_to_review.csv',index=False,encoding='utf-8-sig')
    d[d.target<0].to_csv(OUT/'excluded.csv',index=False,encoding='utf-8-sig')
    pairs=[]
    for a,b in [(1,2),(1,3),(2,3)]:
        mask=d[f'label_{a}'].isin(CLASS_NAMES)&d[f'label_{b}'].isin(CLASS_NAMES)
        pairs.append({'annotators':[a,b],'binary_n':int(mask.sum()),
            'binary_agreement':float((d.loc[mask,f'label_{a}']==d.loc[mask,f'label_{b}']).mean()),
            'cohen_kappa':float(cohen_kappa_score(d.loc[mask,f'label_{a}'],d.loc[mask,f'label_{b}']))})
    binary=d[[f'label_{i}' for i in [1,2,3]]].isin(CLASS_NAMES).all(axis=1)
    nb=(d.loc[binary,[f'label_{i}' for i in [1,2,3]]]=='ng').sum(axis=1).to_numpy()
    pi=(nb*(nb-1)+(3-nb)*(2-nb))/6
    png=nb.sum()/(3*len(nb)); pe=png**2+(1-png)**2
    old_mismatch=None
    if (ROOT/'tong_hop_nhan.csv').exists():
        z=pd.read_csv(ROOT/'tong_hop_nhan.csv').merge(d,on=['stem','pad_index'],suffixes=('_old','_correct'))
        old_mismatch={'matched':len(z),'disagreed':int((z.label_old!=z.label_correct).sum())}
        z[z.label_old!=z.label_correct].to_csv(OUT/'old_merge_mismatches.csv',index=False,encoding='utf-8-sig')
    report={'utc_created':datetime.now(timezone.utc).isoformat(),'sources':sources,
        'image_count':len(d),'original_frame_count':d.stem.nunique(),'usable':int((d.target>=0).sum()),
        'consensus':d.consensus.value_counts().to_dict(),'labels':d[d.target>=0].label.value_counts().to_dict(),
        'pairwise':pairs,'fleiss_kappa_binary_triplets':float((pi.mean()-pe)/(1-pe)),
        'raw_duplicate_groups':int(d.sha256.value_counts().gt(1).sum()),
        'decoded_duplicate_groups':int(d.decoded_sha256.value_counts().gt(1).sum()),
        'old_merged_csv_comparison':old_mismatch,
        'split_method':'StratifiedGroupKFold(7, shuffle=True, random_state=42); fold0=test, fold1=val, rest=train; group=original stem, union exact decoded duplicates',
        'user_capture_information':'User answered no to repeated specimen/capture-session question',
        'splits':{s:{'n':len(g),'frames':g.stem.nunique(),'groups':g.group.nunique(),'labels':g.label.value_counts().to_dict()} for s,g in d[d.target>=0].groupby('split')},
        'dataset_fingerprint':hashlib.sha256(d[['stem','pad_index','label','sha256','split']].to_csv(index=False).encode()).hexdigest()}
    dump('data_audit.json',report)
    montage(d[d.consensus=='excluded'],'review_excluded.jpg','No binary majority: excluded, please review',60)
    montage(d[d.consensus=='majority'].sample(frac=1,random_state=SEED),'review_disagreements.jpg','2/3 majority examples; labels aligned by image key',60)
    print(json.dumps(report,indent=2),flush=True)
    return d

def metrics(y,p,threshold=.5):
    y=np.asarray(y); p=np.asarray(p); pred=(p>=threshold).astype(int)
    cm=confusion_matrix(y,pred,labels=[0,1]); tn,fp,fn,tp=cm.ravel()
    pr,re,f1,_=precision_recall_fscore_support(y,pred,labels=[0,1],zero_division=0)
    return {'n':len(y),'threshold':float(threshold),'accuracy':float(accuracy_score(y,pred)),
        'balanced_accuracy':float(balanced_accuracy_score(y,pred)),
        'roc_auc':float(roc_auc_score(y,p)) if len(set(y))==2 else None,
        'average_precision_ng':float(average_precision_score(y,p)) if len(set(y))==2 else None,
        'macro_f1':float(np.mean(f1)),'precision_good':float(pr[0]),'recall_good':float(re[0]),
        'precision_ng':float(pr[1]),'recall_ng':float(re[1]),'confusion_matrix_good_ng':cm.tolist(),
        'false_accept_ng_as_good':int(fn),'false_reject_good_as_ng':int(fp)}

@torch.inference_mode()
def predict(model,loader,device):
    model.eval(); ps=[]; ys=[]; ls=[]
    for rgb,y,_ in loader:
        x=normalize_torch(rgb.to(device)); y=y.to(device)
        logits=model(x)
        ps.extend(logits.softmax(1)[:,1].cpu().tolist()); ys.extend(y.cpu().tolist())
        ls.extend(F.cross_entropy(logits,y,reduction='none').cpu().tolist())
    return np.asarray(ys),np.asarray(ps),float(np.mean(ls))

def seed_all(seed):
    random.seed(seed); np.random.seed(seed); torch.manual_seed(seed)
    if torch.cuda.is_available(): torch.cuda.manual_seed_all(seed)
    torch.set_num_threads(4)
    torch.backends.cudnn.benchmark=False; torch.backends.cudnn.deterministic=True

def train(args):
    seed_all(SEED)
    d=pd.read_csv(OUT/'annotations_audit.csv'); cache=np.load(OUT/'resized_rgb_cache.npy',mmap_mode='r')
    tr=d[d.split=='train']; va=d[d.split=='val']
    device=torch.device('cuda' if torch.cuda.is_available() else 'cpu')
    print('DEVICE',device,torch.cuda.get_device_name(0) if device.type=='cuda' else '',flush=True)
    model=timm.create_model(MODEL,pretrained=False,num_classes=1000,drop_rate=.2)
    if not PRETRAINED.exists(): raise FileNotFoundError('Cached official ImageNet weights missing: '+str(PRETRAINED))
    from safetensors.torch import load_file
    model.load_state_dict(load_file(str(PRETRAINED)),strict=True)
    model.reset_classifier(2); model.to(device)
    cfg={'architecture':MODEL,'width_multiplier':.5,'input_shape':[1,3,128,128],
        'classes':CLASS_NAMES,'output':'two raw logits; softmax[:,1] = P(NG)',
        'normalization':'RGB float32 /255; per-crop per-channel population mean/std; std=max(std,1e-3)',
        'resize':'half-pixel bilinear edge-clamp, round-half-up to uint8, same formula as firmware',
        'augmentation':'horizontal flip p=.5, affine p=.5 +/-2 degrees +/-2% normalized translation, scale .97..1.03; no vertical flip/cutout',
        'seed':SEED,'max_epochs':args.epochs,'early_stop_patience':10,'minimum_epochs':15,
        'warmup_head_epochs':3,'batch_size':args.batch_size,'backbone_lr':1e-4,'head_lr':3e-4,
        'warmup_head_lr':1e-3,'optimizer':'AdamW','weight_decay':1e-4,'label_smoothing':.03,
        'class_weights':'N/(2*class_count) from train only','vote_weights':{'unanimous':1.,'majority':.75},
        'checkpoint_selection':'validation balanced accuracy @0.5, then ROC-AUC, then negative CE; no test access',
        'pretrained_source':str(PRETRAINED),'pretrained_sha256':sha256(PRETRAINED),
        'pretrained_url':'https://huggingface.co/timm/mobilenetv2_050.lamb_in1k',
        'parameter_count':sum(p.numel() for p in model.parameters()),
        'python':sys.version,'torch':torch.__version__,'timm':timm.__version__,
        'device':str(device),'gpu':torch.cuda.get_device_name(0) if device.type=='cuda' else None,
        'dataset_fingerprint':json.loads((OUT/'data_audit.json').read_text())['dataset_fingerprint'],
        'reproducibility':'Fixed seeds and cudnn deterministic; CUDA grid_sample backward may have rounding nondeterminism.'}
    dump('training_config.json',cfg)
    loader=make_loader(tr,cache,True,args.batch_size); vl=make_loader(va,cache,False,args.batch_size)
    counts=np.bincount(tr.target,minlength=2); cw=torch.tensor(len(tr)/(2*counts),dtype=torch.float32,device=device)
    head_ids={id(p) for p in model.get_classifier().parameters()}
    backbone=[p for p in model.parameters() if id(p) not in head_ids]; head=list(model.get_classifier().parameters())
    optimizer=torch.optim.AdamW([{'params':backbone,'lr':1e-4},{'params':head,'lr':1e-3}],weight_decay=1e-4)
    best=(-1.,-1.,-float('inf')); best_epoch=0; history=[]; start=time.perf_counter()
    for epoch in range(1,args.epochs+1):
        t0=time.perf_counter(); frozen=epoch<=3
        for p in backbone: p.requires_grad_(not frozen)
        model.train()
        if frozen:
            for m in model.modules():
                if isinstance(m,torch.nn.modules.batchnorm._BatchNorm): m.eval()
        factor=.5*(1+math.cos(math.pi*max(epoch-4,0)/max(args.epochs-4,1)))
        optimizer.param_groups[0]['lr']=1e-4*max(factor,.05)
        optimizer.param_groups[1]['lr']=1e-3 if frozen else 3e-4*max(factor,.05)
        total_loss=0.; total_n=0
        for rgb,y,vote_w in loader:
            x=normalize_torch(rgb.to(device),augment=True); y=y.to(device); vote_w=vote_w.to(device,dtype=torch.float32)
            optimizer.zero_grad(set_to_none=True); logits=model(x)
            losses=F.cross_entropy(logits,y,weight=cw,label_smoothing=.03,reduction='none')
            loss=(losses*vote_w).sum()/vote_w.sum()
            if not torch.isfinite(loss): raise FloatingPointError('Non-finite training loss')
            loss.backward(); torch.nn.utils.clip_grad_norm_(model.parameters(),5.); optimizer.step()
            total_loss+=float(loss.detach())*len(y); total_n+=len(y)
        yy,pp,vloss=predict(model,vl,device); m=metrics(yy,pp); score=(m['balanced_accuracy'],m['roc_auc'],-vloss)
        row={'epoch':epoch,'train_loss':total_loss/total_n,'val_ce':vloss,
            'val_balanced_accuracy':m['balanced_accuracy'],'val_auc':m['roc_auc'],
            'val_ng_recall':m['recall_ng'],'val_good_recall':m['recall_good'],
            'lr_backbone':optimizer.param_groups[0]['lr'],'lr_head':optimizer.param_groups[1]['lr'],
            'seconds':time.perf_counter()-t0,'is_best':score>best}
        history.append(row); pd.DataFrame(history).to_csv(OUT/'history.csv',index=False)
        if score>best:
            best=score; best_epoch=epoch
            state={k:v.detach().cpu().clone() for k,v in model.state_dict().items()}
            torch.save(state,OUT/'model2_best_state_dict.pt')
            torch.save({'state_dict':state,'epoch':epoch,'validation':m,'config':cfg},OUT/'model2_checkpoint.pt')
        torch.save({'state_dict':model.state_dict(),'optimizer':optimizer.state_dict(),'epoch':epoch,
            'best_score':best,'best_epoch':best_epoch,'config':cfg,'torch_rng':torch.get_rng_state(),
            'numpy_rng':np.random.get_state(),'cuda_rng':torch.cuda.get_rng_state_all() if device.type=='cuda' else []},OUT/'last_checkpoint.pt')
        print(f"Epoch {epoch:02d}/{args.epochs} train={row['train_loss']:.4f} val={vloss:.4f} "
              f"bal_acc={m['balanced_accuracy']:.4f} AUC={m['roc_auc']:.4f} "
              f"NG_recall={m['recall_ng']:.4f} GOOD_recall={m['recall_good']:.4f} "
              f"{row['seconds']:.1f}s {'BEST' if row['is_best'] else ''}",flush=True)
        if epoch>=15 and epoch-best_epoch>=10:
            print(f'Early stop. Best epoch={best_epoch}',flush=True); break
    dump('training_summary.json',{'best_epoch':best_epoch,'epochs_run':epoch,'total_seconds':time.perf_counter()-start,
         'best_validation_balanced_accuracy_at_0_5':best[0],'best_validation_auc':best[1]})
    del model,optimizer
    if device.type=='cuda': torch.cuda.empty_cache()

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--prepare-only',action='store_true'); parser.add_argument('--export-only',action='store_true')
    parser.add_argument('--epochs',type=int,default=40); parser.add_argument('--batch-size',type=int,default=64)
    args=parser.parse_args()
    if args.prepare_only: prepare(); return
    if not args.export_only:
        if not (OUT/'annotations_audit.csv').exists(): prepare()
        if (OUT/'model2_best_state_dict.pt').exists(): raise FileExistsError('Existing run: use another output directory')
        train(args)
    from export_model import export_evaluate
    export_evaluate(args)

if __name__=='__main__': main()
