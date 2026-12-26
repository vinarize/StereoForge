import onnxruntime as ort, cv2, numpy as np, glob, os, sys
fs=sorted(glob.glob('/mnt/user-data/uploads/Apps--StereoForge/training/*/*.jpg'))
s=ort.InferenceSession('/tmp/zdwork/zipdepth_1024x576.onnx',providers=['CPUExecutionProvider'])
inp=s.get_inputs()[0].name
keep=0
for f in fs:
    out='/tmp/gf/data/'+f.split('/')[-2]+'_'+os.path.basename(f)[:-4]
    if os.path.exists(out+'_d.png'): keep+=1; continue
    im=cv2.imread(f)
    if im is None: continue
    im=cv2.resize(im,(1920,1080),interpolation=cv2.INTER_AREA)
    g=cv2.cvtColor(im,cv2.COLOR_BGR2GRAY)
    if g.std()<12 or g.mean()<20: continue   # flat / black frames
    x=cv2.resize(cv2.cvtColor(im,cv2.COLOR_BGR2RGB),(1024,576),interpolation=cv2.INTER_AREA).astype(np.float32)/255
    d=s.run(None,{inp:x.transpose(2,0,1)[None]})[0].squeeze().astype(np.float32)
    lo,hi=np.percentile(d,1),np.percentile(d,99.5); d=np.clip((d-lo)/max(hi-lo,1e-6),0,1)
    d=cv2.resize(d,(1920,1080),interpolation=cv2.INTER_LINEAR)
    cv2.imwrite(out+'.jpg',im,[cv2.IMWRITE_JPEG_QUALITY,95]); cv2.imwrite(out+'_d.png',(d*65535).astype(np.uint16))
    keep+=1
print('frames kept',keep,'of',len(fs))
