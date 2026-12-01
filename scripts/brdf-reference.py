#!/usr/bin/env python3
"""The reference values source/engine/render/tests/BrdfTests.cpp checks the shaders' BRDF against.

The glTF 2.0 specification's appendix B formulas, and the KHR_materials_ior, _specular, _clearcoat,
_sheen and _anisotropy extensions' for the principled lobes, evaluated independently of
assets/shaders/include/brdf.glsl in double precision; and the split sum's scale and bias and the
sheen's albedo by plain midpoint quadrature over the light's hemisphere (800 by 800 in theta and phi)
rather than by the importance sampling the shader uses. It takes about a minute.
"""
import math
def norm(v):
    l=math.sqrt(sum(x*x for x in v)); return [x/l for x in v]
def dot(a,b): return sum(x*y for x,y in zip(a,b))
def D(nh,a):
    a2=a*a; d=nh*nh*(a2-1)+1; return a2/(math.pi*d*d)
def V(nl,nv,a):
    a2=a*a
    return 0.5/(nl*math.sqrt(nv*nv*(1-a2)+a2)+nv*math.sqrt(nl*nl*(1-a2)+a2))
print("D(0.9,0.5)", D(0.9,0.5))
print("D(1,0.25)", D(1,0.25))
print("V(0.5,0.8,0.3)", V(0.5,0.8,0.3))
# BRDF*cos at a configuration
base=[0.8,0.6,0.4]; metal=0.25; rough=0.5; a=rough*rough
n=[0,0,1]; v=norm([0.3,0,1]); l=norm([-0.5,0.2,1])
h=norm([x+y for x,y in zip(l,v)])
nl=dot(n,l); nv=dot(n,v); nh=dot(n,h); vh=dot(v,h)
f0=[0.04*(1-metal)+b*metal for b in base]
F=[f+(1-f)*(1-vh)**5 for f in f0]
cdiff=[b*(1-metal) for b in base]
res=[((1-Fi)*c/math.pi + Fi*D(nh,a)*V(nl,nv,a))*nl for Fi,c in zip(F,cdiff)]
print("brdf", res)
# LUT by quadrature over l
def lut(nv, rough, N=800):
    a=rough*rough
    v=[math.sqrt(1-nv*nv),0,nv]
    s=b=0.0
    dt=(math.pi/2)/N; dp=math.pi/N
    for i in range(N):
        t=(i+0.5)*dt; st=math.sin(t); ct=math.cos(t)
        for j in range(N):
            p=(j+0.5)*dp
            l=[st*math.cos(p),st*math.sin(p),ct]
            h=norm([l[0]+v[0],l[1]+v[1],l[2]+v[2]])
            vh=dot(v,h); nh=h[2]
            fc=(1-vh)**5
            val=D(nh,a)*V(ct,nv,a)*ct*st*dt*dp*2  # symmetric in phi
            s+=(1-fc)*val; b+=fc*val
    return s,b
for p in [(0.5,0.5),(0.25,0.75),(0.9,0.3),(0.7,1.0)]:
    print("lut",p,lut(*p))
# --- J74c: the principled BSDF's opaque lobes (KHR_materials_ior, _specular, _clearcoat, _sheen,
# _anisotropy), the formulas of the extensions' specifications and the glTF Sample Viewer's.
def cross(a,b): return [a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]]
def mix(a,b,t): return a+(b-a)*t
def ior_f0(ior): return ((ior-1)/(ior+1))**2
print("ior_f0(1.5)", ior_f0(1.5), "ior_f0(2)", ior_f0(2.0))
def schlick_w(c): return (1-min(max(c,0),1))**5
def D_aniso(nh,th,bh,at,ab):
    a2=at*ab; f=[ab*th, at*bh, a2*nh]; w2=a2/dot(f,f); return a2*w2*w2/math.pi
def V_aniso(nl,nv,tv,bv,tl,bl,at,ab):
    gv=nl*math.sqrt((at*tv)**2+(ab*bv)**2+nv*nv); gl=nv*math.sqrt((at*tl)**2+(ab*bl)**2+nl*nl)
    return 0.5/(gv+gl)
MIN_SHEEN=0.07
def D_charlie(nh, r):
    a=max(r,MIN_SHEEN)**2; inv=1/a; s2=max(1-nh*nh,0); return (2+inv)*s2**(inv*0.5)/(2*math.pi)
def lam_helper(x,a):
    o=(1-a)**2
    A=mix(21.5473,25.3245,o); B=mix(3.82987,3.32435,o); C=mix(0.19823,0.16801,o)
    Dd=mix(-1.97760,-1.27393,o); E=mix(-4.32054,-4.85967,o)
    return A/(1+B*x**C)+Dd*x+E
def lam(c,a):
    if abs(c)<0.5: return math.exp(lam_helper(c,a))
    return math.exp(2*lam_helper(0.5,a)-lam_helper(1-c,a))
def V_sheen(nl,nv,r):
    a=max(r,MIN_SHEEN)**2
    return min(max(1/((1+lam(nv,a)+lam(nl,a))*(4*nv*nl)),0),1)
print("D_aniso(0.9,0.3,0.2,0.6,0.25)", D_aniso(0.9,0.3,0.2,0.6,0.25))
print("V_aniso(0.5,0.8,0.3,-0.2,0.4,0.1,0.6,0.25)", V_aniso(0.5,0.8,0.3,-0.2,0.4,0.1,0.6,0.25))
print("D_charlie(0.3,0.5)", D_charlie(0.3,0.5), "D_charlie(0.8,1.0)", D_charlie(0.8,1.0))
print("V_sheen(0.5,0.8,0.5)", V_sheen(0.5,0.8,0.5), "V_sheen(0.2,0.3,0.9)", V_sheen(0.2,0.3,0.9))

# The principled BSDF times n.l at the reference configuration, with lobes.
def principled(base, metal, rough, n, v, l, dF0=(0.04,0.04,0.04), dF90=1.0, comp=(1,1,1),
               aniso=None, sheen=None, coat=None):
    res=[0.0,0.0,0.0]
    nl=dot(n,l)
    if nl>0:
        nv=max(dot(n,v),1e-4); h=norm([x+y for x,y in zip(l,v)])
        nh=max(dot(n,h),0); vh=max(dot(v,h),0)
        r=max(rough,0.08); a=r*r
        if aniso:
            s,t=aniso; b=cross(n,t); at=mix(a,1,s*s)
            spec=(D_aniso(nh,dot(t,h),dot(b,h),at,a)*
                  V_aniso(nl,nv,dot(t,v),dot(b,v),dot(t,l),dot(b,l),at,a))
        else:
            spec=D(nh,a)*V(nl,nv,a)
        f0=[mix(d,bc,metal) for d,bc in zip(dF0,base)]; f90=mix(dF90,1,metal)
        F=[f+(f90-f)*schlick_w(vh) for f in f0]
        cd=[bc*(1-metal) for bc in base]
        res=[((1-Fi)*c/math.pi + Fi*ci*spec)*nl for Fi,c,ci in zip(F,cd,comp)]
        if sheen:
            col,sr,scale=sheen
            sh=D_charlie(nh,sr)*V_sheen(nl,nv,sr)*nl
            res=[x*scale+c*sh for x,c in zip(res,col)]
    if coat:
        cc,cr,nc=coat
        ncv=min(max(dot(nc,v),0),1)
        w=cc*(0.04+0.96*schlick_w(ncv))
        layer=0.0
        ncl=dot(nc,l)
        if ncl>0:
            h=norm([x+y for x,y in zip(l,v)])
            r=max(cr,0.08); a=r*r
            layer=D(max(dot(nc,h),0),a)*V(ncl,max(dot(nc,v),1e-4),a)*ncl
        res=[x*(1-w)+layer*w for x in res]
    return res
f0spec=[min(ior_f0(1.8)*c,1)*0.7 for c in (1.0,0.5,0.25)]
print("specular", principled(base,metal,rough,n,v,l,dF0=f0spec,dF90=0.7))
print("compensated", principled(base,metal,rough,n,v,l,comp=(1.1,1.2,1.3)))
print("anisotropic", principled(base,metal,rough,n,v,l,aniso=(0.6,[1,0,0])))
print("sheen", principled(base,metal,rough,n,v,l,sheen=([0.9,0.3,0.5],0.4,0.8)))
print("coat", principled(base,metal,rough,n,v,l,coat=(0.8,0.2,norm([0.1,0,1]))))
print("coat-behind", principled(base,metal,rough,n,v,[-x for x in l],coat=(0.8,0.2,norm([0.1,0,1]))))
# The bent normal of the anisotropic image-based lighting.
def bent(n,v,b,s,r):
    t=cross(b,v); an=cross(t,b); f=(1-s*(1-r))**4
    return norm([mix(x,y,f) for x,y in zip(an,n)])
print("bent", bent(n,v,[0,1,0],0.8,0.3))
# The sheen's directional albedo by quadrature over the light's hemisphere.
def sheen_albedo(nv, r, N=800):
    v=[math.sqrt(1-nv*nv),0,nv]; s=0.0
    dt=(math.pi/2)/N; dp=math.pi/N
    for i in range(N):
        t=(i+0.5)*dt; st=math.sin(t); ct=math.cos(t)
        for j in range(N):
            p=(j+0.5)*dp
            l=[st*math.cos(p),st*math.sin(p),ct]
            h=norm([l[0]+v[0],l[1]+v[1],l[2]+v[2]])
            s+=D_charlie(h[2],r)*V_sheen(ct,nv,r)*ct*st*dt*dp*2
    return s
for p in [(0.5,0.5),(0.9,0.3),(0.2,1.0),(0.7,0.8)]:
    print("sheen_albedo",p,sheen_albedo(*p))
