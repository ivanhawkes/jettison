#!/usr/bin/env python3
"""The reference values source/engine/render/tests/BrdfTests.cpp checks the shaders' BRDF against.

The glTF 2.0 specification's appendix B formulas, and the KHR_materials_ior, _specular, _clearcoat,
_sheen, _anisotropy, _transmission and _volume extensions' for the principled lobes, and pre-integrated
skin's diffusion (Penner and Borshukov, GPU Pro 2, 2011) and hair's scattering (Marschner et al., 2003,
as Karis fits it, 2016), evaluated independently of
assets/shaders/include/brdf.glsl in double precision; and the split sum's scale and bias and the
sheen's albedo by plain midpoint quadrature over the light's hemisphere (800 by 800 in theta and phi)
rather than by the importance sampling the shader uses, and the skin's by uniform midpoints along the
ring rather than the shader's cubic spacing. It takes about a minute.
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

# --- J74d: KHR_materials_transmission and _volume, the extensions' formulas and the glTF Sample
# Viewer's: the IOR's scaling of the roughness let through, Beer's law, the way through the volume by
# Snell's law, and the specular BTDF about the light mirrored through the surface, times |n.l|.
def transmission_roughness(r, ior): return r*min(max(ior*2-2,0),1)
def attenuation(c, d, dist):
    if d==math.inf or dist<=0: return [1.0,1.0,1.0]
    return [x**(dist/d) for x in c]
def transmission_ray(n, v, thickness, ior):
    # Snell's law from first principles: the tangential part scaled by 1/ior, the normal part to unit length.
    i=[-x for x in v]; c=-dot(n,i); t=[x+c*y for x,y in zip(i,n)]
    tt=[x/ior for x in t]; s=math.sqrt(1-dot(tt,tt))
    return [(x-s*y)*thickness for x,y in zip(tt,n)]
def btdf(n, v, l, a):
    nl=-dot(n,l)
    if nl<=0: return 0.0
    m=[x+2*nl*y for x,y in zip(l,n)]; h=norm([x+y for x,y in zip(m,v)])
    return D(max(dot(n,h),0),a)*V(nl,max(dot(n,v),1e-4),a)*nl
def transmitting(base, metal, rough, n, v, l, t, ior, transmittance):
    res=[0.0,0.0,0.0]; nl=dot(n,l)
    cd=[bc*(1-metal) for bc in base]
    f0=[mix(0.04,bc,metal) for bc in base]
    if nl>0:
        nv=max(dot(n,v),1e-4); h=norm([x+y for x,y in zip(l,v)])
        r=max(rough,0.08); a=r*r
        F=[f+(1-f)*schlick_w(max(dot(v,h),0)) for f in f0]
        res=[((1-Fi)*c*(1-t)/math.pi + Fi*D(max(dot(n,h),0),a)*V(nl,nv,a))*nl for Fi,c in zip(F,cd)]
    else:
        r=max(rough,0.08); a=max(transmission_roughness(r*r,ior),0.08**2)
        m=[x-2*nl*y for x,y in zip(l,n)]; h=norm([x+y for x,y in zip(m,v)])
        F=[f+(1-f)*schlick_w(max(dot(v,h),0)) for f in f0]
        res=[(1-Fi)*c*tr*t*btdf(n,v,l,a) for Fi,c,tr in zip(F,cd,transmittance)]
    return res
print("transmission_roughness", transmission_roughness(0.5,1.25), transmission_roughness(0.4,2.0))
print("attenuation", attenuation([0.8,0.5,0.2],0.5,0.25))
print("transmission_ray", transmission_ray(n,v,2.0,1.5))
print("btdf", btdf(n,v,norm([0.5,-0.2,-1]),0.25), btdf(n,v,norm([0.2,0.1,-1]),0.04))
tr=[0.9,0.7,0.5]
print("transmitting-front", transmitting(base,metal,rough,n,v,l,0.6,1.5,tr))
print("transmitting-behind", transmitting(base,metal,rough,n,v,[-x for x in l],0.6,1.5,tr))
print("transmitting-behind-ior", transmitting(base,metal,rough,n,v,[-x for x in l],0.6,1.2,tr))

# --- J58a: pre-integrated skin. d'Eon and Luebke's six Gaussians (GPU Gems 3, chapter 14), variances in
# square millimetres with their red, green and blue weights; each colour's radius is its profile's
# root-mean-square distance in the plane, sqrt(sum of 2 w v). Penner's diffusion is the profile's mean of
# the clamped cosine around a ring of the given curvature (radius over the ring's, by colour), by
# uniform midpoints over an arc reaching further than the shader's.
SKIN=[(0.0064,(0.233,0.455,0.649)),(0.0484,(0.100,0.336,0.344)),(0.187,(0.118,0.198,0.0)),
      (0.567,(0.113,0.007,0.007)),(1.99,(0.358,0.004,0.0)),(7.41,(0.078,0.0,0.0))]
SKIN_RADIUS=[math.sqrt(sum(2*w[c]*var for var,w in SKIN)) for c in range(3)]
print("skin_radius", SKIN_RADIUS)
# A ring is lit the same along the axis it curves about, so each Gaussian enters as its marginal
# along the ring, normalised over a line.
def skin_profile(c, d):
    return sum(w[c]*math.exp(-d*d/(2*var))/math.sqrt(2*math.pi*var) for var,w in SKIN)
def skin_diffusion(nl, k, N=200000):
    if k<=0: return [max(nl,0.0)]*3
    th=math.acos(nl); reach=min(math.pi,30*k); out=[]
    for c in range(3):
        lit=tot=0.0
        for i in range(N):
            x=(-1+(i+0.5)*2/N)*reach
            w=skin_profile(c, 2*abs(math.sin(x/2))/k*SKIN_RADIUS[c])
            lit+=w*max(math.cos(th+x),0.0); tot+=w
        out.append(lit/tot)
    return out
for p in [(0.5,0.05),(0.0,0.1),(-0.2,0.3),(0.8,1.0),(-0.6,0.6)]:
    print("skin_diffusion",p,skin_diffusion(*p))
# The base with the skin's diffusion in place of the diffuse lobe's n.l, weighed by Burley's diffuse
# (Disney, 2012) in place of the Fresnel term's share, in front of the surface and behind it, where only
# the diffuse lobe's is left.
def burley(nl, nv, vh, rough):
    f90=0.5+2*rough*vh*vh
    return (1+(f90-1)*schlick_w(max(nl,0)))*(1+(f90-1)*schlick_w(nv))
def skinned(base, metal, rough, n, v, l, diffusion):
    nl=dot(n,l); h=norm([x+y for x,y in zip(l,v)]); vh=max(dot(v,h),0)
    f0=[mix(0.04,bc,metal) for bc in base]
    F=[f+(1-f)*schlick_w(vh) for f in f0]
    cd=[bc*(1-metal) for bc in base]
    spec=0.0
    if nl>0:
        r=max(rough,0.08); a=r*r
        spec=D(max(dot(n,h),0),a)*V(nl,max(dot(n,v),1e-4),a)*nl
    weigh=burley(nl,max(dot(n,v),1e-4),vh,rough)
    return [c/math.pi*d*weigh + Fi*spec for Fi,c,d in zip(F,cd,diffusion)]
print("skinned-front", skinned(base,metal,rough,n,v,l,[0.9,0.7,0.6]))
print("skinned-behind", skinned(base,metal,rough,n,v,[-x for x in l],[0.2,0.05,0.01]))

# --- J58b: the eye. The iris seen through the cornea by parallax: the view refracted into the cornea by
# Snell's law from first principles, then followed down a height along the normal to a plane parallel to
# the surface, the way there in the surface's plane; the cornea's height a dome over the iris; and the
# limbal ring's darkening, a smoothstep either side of the iris's rim.
def iris_parallax(n, v, height, ior):
    i=[-x for x in v]; c=-dot(n,i); t=[x+c*y for x,y in zip(i,n)]
    tt=[x/ior for x in t]; s=math.sqrt(1-dot(tt,tt))
    r=[x-s*y for x,y in zip(tt,n)]
    down=max(-dot(r,n),0.1)
    return [(x-y*dot(r,n))*height/down for x,y in zip(r,n)]
def cornea_height(d, radius, centre):
    return centre*max(1-(d/radius)**2,0.0)
def limbal_darkening(d, radius, width, strength):
    a=min(abs(d-radius)/width,1.0)
    return 1-strength*(1-a*a*(3-2*a))
print("iris_parallax", iris_parallax(n,v,0.003,1.376), iris_parallax(norm([0.2,-0.1,1]),norm([-0.6,0.3,1]),0.002,1.376))
print("cornea_height", cornea_height(0.1,0.25,0.003), cornea_height(0.3,0.25,0.003))
print("limbal_darkening", limbal_darkening(0.24,0.25,0.03,0.6), limbal_darkening(0.3,0.25,0.03,0.6))

# --- J74's review: the layers weigh the base alike on either side of the terminator, transmission taking
# its share of the skin's diffuse lobe and the sheen scaling what the skin carries round and what is let
# through; and the environment's base, the diffuse lobe and the light let through taking what a
# dielectric's compensated specular lobe leaves of the light.
def layered(base, metal, rough, n, v, l, t=0.0, ior=1.5, transmittance=(1,1,1), diffusion=None,
            sheen=None):
    nl=dot(n,l); nv=max(dot(n,v),1e-4); h=norm([x+y for x,y in zip(l,v)])
    f0=[mix(0.04,bc,metal) for bc in base]
    cd=[bc*(1-metal) for bc in base]
    share=[c*(1-t) for c in cd]
    res=[0.0,0.0,0.0]
    if nl>0:
        r=max(rough,0.08); a=r*r
        F=[f+(1-f)*schlick_w(max(dot(v,h),0)) for f in f0]
        spec=D(max(dot(n,h),0),a)*V(nl,nv,a)
        lobe=[burley(nl,nv,max(dot(v,h),0),rough)*d for d in diffusion] if diffusion else [(1-Fi)*nl for Fi in F]
        res=[s/math.pi*c + Fi*spec*nl for Fi,s,c in zip(F,share,lobe)]
    elif diffusion:
        res=[s/math.pi*d*burley(nl,nv,max(dot(v,h),0),rough) for s,d in zip(share,diffusion)]
    if t>0 and nl<0:
        r=max(rough,0.08); a=max(transmission_roughness(r*r,ior),0.08**2)
        m=[x-2*nl*y for x,y in zip(l,n)]; hm=norm([x+y for x,y in zip(m,v)])
        F=[f+(1-f)*schlick_w(max(dot(v,hm),0)) for f in f0]
        res=[x+(1-Fi)*c*tr*t*btdf(n,v,l,a) for x,Fi,c,tr in zip(res,F,cd,transmittance)]
    if sheen:
        col,sr,scale=sheen
        sh=D_charlie(max(dot(n,h),0),sr)*V_sheen(nl,nv,sr)*nl if nl>0 else 0.0
        res=[x*scale+c*sh for x,c in zip(res,col)]
    return res
behind=[-x for x in l]
skin_back=[0.2,0.05,0.01]; velvet=([0.9,0.3,0.5],0.4,0.8)
print("layered-skin-transmission-behind",
      layered(base,metal,rough,n,v,behind,t=0.6,transmittance=tr,diffusion=skin_back))
print("layered-sheen-transmission-behind",
      layered(base,metal,rough,n,v,behind,t=0.6,transmittance=tr,sheen=velvet))
print("layered-skin-sheen-behind",
      layered(base,metal,rough,n,v,behind,diffusion=skin_back,sheen=velvet))
print("layered-skin-transmission-front",
      layered(base,metal,rough,n,v,l,t=0.6,transmittance=tr,diffusion=[0.9,0.7,0.6]))
def env_base(base, metal, dF0, dF90, scale, bias, irradiance, prefiltered, dacc, sacc, t=0.0,
             transmitted=(0,0,0)):
    albedo=scale+bias
    f0=[mix(d,bc,metal) for d,bc in zip(dF0,base)]; f90=mix(dF90,1,metal)
    comp=[1+f*(1/albedo-1) for f in f0]
    refl=[f*scale+f90*bias for f in f0]
    diel=[(d*scale+dF90*bias)*c for d,c in zip(dF0,comp)]
    left=[max(1-x,0) for x in diel]
    cd=[bc*(1-metal) for bc in base]
    diffuse=[i*c*lf for i,c,lf in zip(irradiance,cd,left)]
    res=[df*dacc+p*r*c*sacc for df,p,r,c in zip(diffuse,prefiltered,refl,comp)]
    if t>0:
        res=[x+(tm*c*lf-df*dacc)*t for x,tm,c,lf,df in zip(res,transmitted,cd,left,diffuse)]
    return res
s05,b05=lut(0.5,0.5)
for name,dF0,dF90 in [("none",(0,0,0),0.0),("ior-1.5",(0.04,0.04,0.04),1.0),("full",(1,1,1),1.0)]:
    print("env-white", name, env_base([1,1,1],0.0,dF0,dF90,s05,b05,[1,1,1],[1,1,1],1.0,1.0))
dielectric=(0.04,0.04,0.04); irradiance=[0.3,0.4,0.5]; prefiltered=[0.9,0.7,0.6]
print("env-base", env_base(base,metal,dielectric,1.0,0.8349166,0.0223474,irradiance,prefiltered,
                          0.7,0.9))
print("env-base-transmission", env_base(base,metal,dielectric,1.0,0.8349166,0.0223474,irradiance,
                                        prefiltered,0.7,0.9,t=0.6,transmitted=[0.2,0.5,0.3]))
# --- J59b: hair. Marschner et al.'s fibre (2003) with Karis's real-time fits (2016): R, TT and TRT,
# each a Gaussian in the sum of the light's and the view's sines along the fibre (R's by d'Eon et al.'s
# non-separable tilt and width, 2014) times a lobe round it, and Kajiya and Kay's diffuse
# for the light among the strands, per unit of the light's irradiance, with no n.l.
HAIR_IOR=1.55; HAIR_TILT=0.07; HAIR_MIN_ROUGH=0.15
# A lobe narrower than 0.01 keeps its shape but not its energy; a colour is at least 0.0001; and R keeps
# 0.3 with the light straight behind.
HAIR_PEAK_WIDTH=0.01; HAIR_MIN_COLOUR=1e-4; HAIR_R_BEHIND=0.3
def hair_gauss(w,x): return math.exp(-0.5*x*x/(w*w))/(math.sqrt(2*math.pi)*max(w,HAIR_PEAK_WIDTH))
def hair_fresnel(c): f0=ior_f0(HAIR_IOR); return f0+(1-f0)*schlick_w(c)
def hair(colour, rough, t, v, l, spec=1.0, backlit=1.0, scatter=1.0):
    sl=max(-1,min(1,dot(t,l))); sv=max(-1,min(1,dot(t,v)))
    floored=[max(c,HAIR_MIN_COLOUR) for c in colour]
    ti,tr=math.asin(sl),math.asin(sv); th=sl+sv; cd=max(math.cos((tr-ti)/2),1e-4)
    la=[a-b*sl for a,b in zip(l,t)]; va=[a-b*sv for a,b in zip(v,t)]
    across=math.sqrt(dot(la,la)*dot(va,va))
    cphi=max(-1,min(1,dot(la,va)/across)) if across>1e-4 else 1.0
    chalf=math.sqrt(max(0,min(1,0.5+0.5*cphi)))
    w=max(rough,HAIR_MIN_ROUGH)**2
    st=math.sin(HAIR_TILT); shift=2*st*(st*sv-math.cos(HAIR_TILT)*chalf*math.sqrt(max(0,1-sv*sv)))
    r=spec*hair_gauss(w*max(math.sqrt(2)*chalf,0.01),th-shift)*0.25*chalf*hair_fresnel(math.sqrt(max(0,min(1,0.5+0.5*dot(l,v)))))
    r*=mix(1,HAIR_R_BEHIND,max(0,min(1,-dot(l,v))))
    eta=1.19/cd+0.36*cd; a=1/eta
    h=chalf*(1+a*(0.6-0.8*cphi)); h2=min(h*h,1)
    ftt=hair_fresnel(cd*math.sqrt(1-h2))
    ttw=backlit*hair_gauss(w/2,th-HAIR_TILT/2)*(1-ftt)**2*math.exp(-3.65*cphi-3.98)
    ftrt=hair_fresnel(cd/2)
    trtw=hair_gauss(2*w,th-2*HAIR_TILT)*(1-ftrt)**2*ftrt*math.exp(17*cphi-16.78)
    kk=math.sqrt(max(0,1-sl*sl))*scatter/math.pi
    # Among the strands: the colour by the side the light is on, the hair's from the viewer's, a
    # fibre's (its square root) from behind the strand (Zinke et al.'s dual scattering, 2008).
    va_len=math.sqrt(dot(va,va)); facing=[x/va_len for x in va] if va_len>1e-4 else v
    behind=max(0,min(1,-dot(facing,l)))
    return [r+(f**(math.sqrt(max(0,1-h2*a*a))/(2*cd)))*ttw+(f**(0.8/cd))*trtw
            +mix(c,math.sqrt(f),behind)*kk for c,f in zip(colour,floored)]
hair_t=[0,1,0]; hair_v=norm([0.2,0.1,1]); hair_c=[0.5,0.3,0.1]
for name,hl in [("front",[0.3,0.5,0.8]),("behind",[-0.1,0.3,-1]),("side",[1,-0.2,0.1])]:
    print("hair", name, hair(hair_c,0.4,hair_t,hair_v,norm(hl)))
print("hair-r", hair([0,0,0],0.4,hair_t,[0,0,1],[0,math.sin(-0.14),math.cos(-0.14)],scatter=0),
      hair([0,0,0],0.4,hair_t,[0,0,1],[0,math.sin(0.14),math.cos(0.14)],scatter=0))
# Dark hair with the light straight behind it, across the fibre: R narrower than the peak's width.
print("hair-behind-dark", hair([0.0137,0.0003,0],0.4,hair_t,[0,0,1],norm([0.02,0,-1])))
