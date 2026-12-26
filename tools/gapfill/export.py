import torch, numpy as np, struct, sys
sys.path.insert(0,'/tmp/gf')
from gapnet import GapNet
# (name, input A, input B or None, stride, dilation, upA, firstLayer) in the order the app runs them
LAYERS=[('e0',1,1,0,1),('e1a',2,1,0,0),('e1b',1,1,0,0),('e2a',2,1,0,0),('e2b',1,1,0,0),('e2c',1,2,0,0),
        ('e3a',2,1,0,0),('e3b',1,2,0,0),('e3c',1,4,0,0),('d2a',1,1,1,0),('d2b',1,1,0,0),('d1a',1,1,1,0),
        ('d1b',1,1,0,0),('d0a',1,1,1,0),('out',1,1,0,0)]
def pack(net):
    sd=net.state_dict(); blob=[]; table=[]
    for name,stride,dil,up,first in LAYERS:
        W=sd[name+'.weight'].numpy(); B=sd[name+'.bias'].numpy()
        OC,IC=W.shape[:2]
        ICp = 8 if first else ((IC+3)//4)*4
        OCp=((OC+3)//4)*4
        Wp=np.zeros((OCp,ICp,3,3),np.float32); Wp[:OC,:IC]=W
        Bp=np.zeros(OCp,np.float32); Bp[:OC]=B
        # float4 per (output group o, input channel ic, tap t): the group's 4 outputs
        w4=Wp.reshape(OCp//4,4,ICp,9).transpose(0,2,3,1)   # o, ic, t, 4
        wOff=len(blob)//4; blob+=list(w4.reshape(-1))
        bOff=len(blob)//4; blob+=list(Bp)
        table.append((OCp//4,ICp//4,wOff,bOff,stride,dil,up,first))
    return np.array(blob,np.float32), table
if __name__=='__main__':
    net=GapNet(); net.load_state_dict(torch.load(sys.argv[1],weights_only=False)['net'])
    blob,table=pack(net)
    with open(sys.argv[2],'wb') as f:
        f.write(b'SFGN'); f.write(struct.pack('<ii',1,len(table)))
        for t in table: f.write(struct.pack('<8i',*t))
        f.write(struct.pack('<i',len(blob)//4)); f.write(blob.tobytes())
    print('layers',len(table),'float4s',len(blob)//4,'bytes',len(blob)*4)
    for n,t in zip(LAYERS,table): print(n[0],t)
