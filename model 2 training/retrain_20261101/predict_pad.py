"""Predict already-cropped pad image(s) using exported float ONNX."""
import argparse, json
from pathlib import Path
import numpy as np
import onnxruntime as ort
from PIL import Image
from train import OUT, resize_rgb, normalize_np

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('images',nargs='+',type=Path)
    parser.add_argument('--threshold',type=float)
    args=parser.parse_args()
    contract=json.loads((OUT/'deployment_contract.json').read_text(encoding='utf-8'))
    threshold=args.threshold if args.threshold is not None else contract['decision_threshold_float']
    if not 0<=threshold<=1: parser.error('--threshold must be between 0 and 1')
    opts=ort.SessionOptions(); opts.intra_op_num_threads=4
    session=ort.InferenceSession(str(OUT/'model2_float.onnx'),sess_options=opts,providers=['CPUExecutionProvider'])
    for p in args.images:
        with Image.open(p) as image: x=normalize_np(resize_rgb(image)[None])
        logits=session.run(['output'],{'input':x})[0]
        exp=np.exp(logits-logits.max(axis=1,keepdims=True)); prob=exp/exp.sum(axis=1,keepdims=True)
        p_ng=float(prob[0,1])
        print(json.dumps({'file':str(p),'p_good':float(prob[0,0]),'p_ng':p_ng,
                          'threshold':threshold,'result':'NG' if p_ng>=threshold else 'GOOD'},ensure_ascii=False))

if __name__=='__main__': main()
