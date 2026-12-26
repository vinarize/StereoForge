import torch, torch.nn as nn, torch.nn.functional as F
def C(i,o,s=1,d=1): return nn.Conv2d(i,o,3,s,padding=d,dilation=d)
class GapNet(nn.Module):
    """Input: RGB (gap zeroed), gap mask, depth (gap holds the far side's depth). Output: RGB for the gap.
    Thin at full resolution (it runs per frame as a shader on the gap's tiles); the work is at 1/2..1/8."""
    def __init__(s):
        super().__init__()
        s.e0=C(5,12)
        s.e1a=C(12,16,2); s.e1b=C(16,16)
        s.e2a=C(16,24,2); s.e2b=C(24,24); s.e2c=C(24,24,1,2)
        s.e3a=C(24,32,2); s.e3b=C(32,32,1,2); s.e3c=C(32,32,1,4)
        s.d2a=C(32+24,24); s.d2b=C(24,24)
        s.d1a=C(24+16,16); s.d1b=C(16,16)
        s.d0a=C(16+12,12); s.out=C(12,3)
    def forward(s,x):
        a=F.relu
        e0=a(s.e0(x))
        e1=a(s.e1b(a(s.e1a(e0))))
        e2=a(s.e2c(a(s.e2b(a(s.e2a(e1))))))
        e3=a(s.e3c(a(s.e3b(a(s.e3a(e2))))))
        up=lambda t,r: F.interpolate(t,size=r.shape[-2:],mode='nearest')
        d2=a(s.d2b(a(s.d2a(torch.cat([up(e3,e2),e2],1)))))
        d1=a(s.d1b(a(s.d1a(torch.cat([up(d2,e1),e1],1)))))
        d0=a(s.d0a(torch.cat([up(d1,e0),e0],1)))
        return torch.tanh(s.out(d0))   # a correction to the stretched gap, -1..1
if __name__=='__main__':
    m=GapNet(); print(sum(p.numel() for p in m.parameters()),'params')
    from torch.utils.flop_counter import FlopCounterMode
    x=torch.zeros(1,5,1080,1920)
    with FlopCounterMode(display=False) as f: m(x)
    print('GFLOPs per 1920x1080 frame', f.get_total_flops()/1e9)
