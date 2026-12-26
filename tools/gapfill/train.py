import torch, torch.nn.functional as F, numpy as np, cv2, glob, time, os, sys, random
from gapnet import GapNet
torch.set_num_threads(2)
CROP=128; BATCH=12
fs=sorted(glob.glob('/tmp/gf/data/*_d.png'))
IM=[cv2.imread(f.replace('_d.png','.jpg')) for f in fs]
DP=[(cv2.imread(f,cv2.IMREAD_UNCHANGED).astype(np.float32)/65535) for f in fs]
print('frames',len(IM)); sys.stdout.flush()

def gapmask(D,k):
    """Background beside a near object, on its right (where a gap opens in the right eye):
    width = k pixels per unit of depth drop, up to 48."""
    H,W=D.shape; m=np.zeros((H,W),bool)
    for o in range(1,49):
        drop=np.zeros((H,W),np.float32); drop[:,o:]=D[:,:-o]-D[:,o:]
        m|=(drop>0.08)&(drop*k>o)
    return m

def prefill(c,m,dg):
    # the stretch a shader can do cheaply: each gap run repeats the pixel just past its far (background) end
    st=c.copy()
    for y in range(m.shape[0]):
        xs=np.nonzero(m[y])[0]
        if len(xs)==0: continue
        for r in np.split(xs,np.nonzero(np.diff(xs)>1)[0]+1):
            l,rr=r[0]-1,r[-1]+1
            cand=[(dg[y,q],q) for q in (l,rr) if 0<=q<m.shape[1]]
            if cand: st[y,r]=c[y,min(cand)[1]]
    return st

def sample():
    while True:
        i=random.randrange(len(IM)); im=IM[i]; D=DP[i]
        H,W=D.shape
        y=random.randrange(0,H-CROP); x=random.randrange(0,W-CROP-48)
        d=D[y:y+CROP,x:x+CROP+48].copy(); c=im[y:y+CROP,x:x+CROP+48].copy()
        if random.random()<0.5: d=d[:,::-1].copy(); c=c[:,::-1].copy()   # gaps on the left side (the other eye)
        k=random.uniform(18,70)
        m=gapmask(d,k)[:,48:]; d=d[:,48:]; c=c[:,48:]
        if m.sum()<150: continue
        # depth in the gap: the far side's (what the shader knows there)
        dg=d.copy()
        for yy in range(CROP):
            row=m[yy]
            if row.any():
                xs=np.nonzero(row)[0]
                # far side = the gap end that isn't touching the near object
                for x0 in xs: pass
        far=cv2.erode(np.where(m,1.0,d).astype(np.float32),np.ones((1,9),np.uint8))
        dg=np.where(m,np.minimum(far,d),d)
        if random.random()<0.5: c=c[::-1].copy(); m=m[::-1].copy(); dg=dg[::-1].copy(); d=d[::-1].copy()
        return c,m,dg,prefill(c,m,dg)

def batch():
    X=[];Y=[];M=[]
    for _ in range(BATCH):
        c,m,dg,st=sample()
        rgb=torch.from_numpy(c[:,:,::-1].copy()).permute(2,0,1).float()/255
        pre=torch.from_numpy(st[:,:,::-1].copy()).permute(2,0,1).float()/255
        mm=torch.from_numpy(m.astype(np.float32))[None]
        X.append(torch.cat([pre,mm,torch.from_numpy(dg.astype(np.float32))[None]],0)); Y.append(rgb); M.append(mm)
    return torch.stack(X),torch.stack(Y),torch.stack(M)

net=GapNet(); opt=torch.optim.AdamW(net.parameters(),lr=2e-3,weight_decay=1e-4)
step=0
if os.path.exists('/tmp/gf/ckpt3.pt'):
    ck=torch.load('/tmp/gf/ckpt3.pt',weights_only=False); net.load_state_dict(ck['net']); opt.load_state_dict(ck['opt']); step=ck['step']
total=int(sys.argv[2]) if len(sys.argv)>2 else 8000
limit=float(sys.argv[1]) if len(sys.argv)>1 else 500
t0=time.time(); acc=0; n=0
while time.time()-t0<limit and step<total:
    lr=2e-3*0.5*(1+np.cos(np.pi*min(1,step/total)))+5e-5
    for g in opt.param_groups: g['lr']=lr
    X,Y,M=batch()
    P=(X[:,:3]+net(X)*X[:,3:4]).clamp(0,1)
    w=M.expand_as(Y); l1=(torch.abs(P-Y)*w).sum()/w.sum().clamp(min=1)
    gx=lambda t: t[...,:,1:]-t[...,:,:-1]; gy=lambda t: t[...,1:,:]-t[...,:-1,:]
    lg=(torch.abs(gx(P)-gx(Y))*w[...,:,1:]).sum()/w.sum()+(torch.abs(gy(P)-gy(Y))*w[...,1:,:]).sum()/w.sum()
    loss=l1+0.5*lg
    opt.zero_grad(); loss.backward(); opt.step()
    acc+=l1.item(); n+=1; step+=1
    if step%100==0: print(f'step {step} gap L1 {acc/n*255:.2f} (0-255 units) lr {lr:.5f}'); sys.stdout.flush(); acc=0;n=0
torch.save({'net':net.state_dict(),'opt':opt.state_dict(),'step':step},'/tmp/gf/ckpt3.pt')
print('saved at step',step)
