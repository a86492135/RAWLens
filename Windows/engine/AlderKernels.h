// RawLens Windows • GPL-3.0-only
// Port of macOS 3.9.0 Alder 1.7.0 Develop.metal. Pixel functions are shared
// by both backends. The final 8-bit cleanup uses float intermediates.
#pragma once
#include "AlderMath.h"

namespace alder::pixel {
struct Frame {
    uint w,h,flip,tone;
    uint4 black;
    float4 wb,r0,r1,r2;
    uint nh,ns,sharp,xt;
    uint phases[36];
    float white,clipValue; uint fixedWhite;float floorG;
    uint pitch,left,top,chromaISO;
    uint engine3;
    float noiseRead2,noiseShot,headroom;
};
ALDER_PIXEL uint chan(const Frame& f,int2 p){
    uint k=(p.y&1)*2+(p.x&1);
    return f.phases[k];
}
ALDER_PIXEL uint signalAt(const Frame& f,const ushort* sensor,int2 p){
    return uint(max(0,int(sensor[(f.top+p.y)*f.pitch+f.left+p.x])-int(f.black[chan(f,p)])));
}
// Mirroring at the edge preserves parity. Compute four reflected
// coordinates once and share phase, black and white balance across taps.
ALDER_PIXEL float bayerTap(const Frame& f,const ushort* sensor,uint index,uint phase,float norm){
    return saturate(float(max(0,int(sensor[index])-int(f.black[phase])))*f.wb[phase]*norm);
}
// Variance after applying the gain to the linear sample. The argument v
// already includes one factor of gain in the shot-noise term.
ALDER_PIXEL float bayerSigma(const Frame& f,float v,float gain){
    return sqrt(gain*(gain*f.noiseRead2+v*f.noiseShot));
}
// At a sloping step, both axial estimates can cross the same edge. Pair
// adjacent greens on each side, then locate the measured red/blue sample
// between its two same-colour plateaus. Far corners must support that
// interpretation too, otherwise keep the texture estimate.
ALDER_PIXEL float diagonalGreen(float g,float v,float sigma,float2 lr,float2 ud,
                    float2 cx,float2 cy,float4 corners){
    float2 forward=abs(lr-ud)+abs(cx-cy),reverse=abs(lr-ud.yx())+abs(cx-cy.yx());
    bool down=forward.x+forward.y<reverse.x+reverse.y;
    float2 residual=down?forward:reverse;
    float2 greens=.5f*(lr+(down?ud:ud.yx()));
    float2 sides=.5f*(cx+(down?cy:cy.yx()));
    residual+=abs(sides-(down?corners.xw():corners.yz()));
    float span=sides.y-sides.x,noise=.0005f+sigma;
    float t=saturate(.5f+(v-.5f*(sides.x+sides.y))*span/(span*span+4.f*noise*noise));
    float confidence=smoothstep(.35f,2.f,abs(span)/(residual.x+residual.y+3.f*noise));
    float nearest=min(abs(v-sides.x),abs(v-sides.y));
    confidence*=1.f-smoothstep(.02f,.16f,nearest/(abs(span)+noise));
    return mix(g,mix(greens.x,greens.y,t),confidence);
}
// Keep Bayer phases together in a SIMD group. Interleaved columns
// otherwise serialize green interpolation and the red/blue path. This is
// a permutation only: each output site keeps its physical coordinates.
// Odd-width rows end in an extra even column.
ALDER_PIXEL uint2 bayerSite(const Frame& f,uint2 lane){

    uint split=(f.w+1u)/2u;
    uint col=lane.x<split ? lane.x*2u : (lane.x-split)*2u+1u;
    return uint2(col,lane.y);
}
ALDER_PIXEL ushort2 greenRAW(const Frame& f,const ushort* sensor,float norm,uint2 lane){
    uint2 pos=bayerSite(f,lane);
    int2 p=int2(pos);
    float v=saturate(signalAt(f,sensor,p)*f.wb[chan(f,p)]*norm),g=v;
    if((chan(f,p)&1)==0){
        // Hamilton-Adams green reconstruction with a continuous direction weight.
        const uint center=(f.top+pos.y)*f.pitch+f.left+pos.x;
        const uint h=chan(f,p+int2(1,0)),k=chan(f,p+int2(0,1)),own=chan(f,p);
        const int pitch=int(f.pitch);
        const int left=p.x==0?1:-1, right=pos.x+1==f.w?-1:1;
        const int up=p.y==0?pitch:-pitch,down=pos.y+1==f.h?-pitch:pitch;
        const int xm=max(-2,2-2*p.x),xp=min(2,2*(int(f.w)-2-p.x));
        const int ym=max(-2,2-2*p.y)*pitch,yp=min(2,2*(int(f.h)-2-p.y))*pitch;
        float l=bayerTap(f,sensor,center+left,h,norm),r=bayerTap(f,sensor,center+right,h,norm);
        float u=bayerTap(f,sensor,center+up,k,norm),d=bayerTap(f,sensor,center+down,k,norm);
        float2 cx=float2(bayerTap(f,sensor,center+xm,own,norm),bayerTap(f,sensor,center+xp,own,norm));
        float2 cy=float2(bayerTap(f,sensor,center+ym,own,norm),bayerTap(f,sensor,center+yp,own,norm));
        float dx=2*v-cx.x-cx.y,dy=2*v-cy.x-cy.y;
        float ex=abs(l-r)+abs(dx)+.0005f,ey=abs(u-d)+abs(dy)+.0005f;
        // Permit subpixel curvature only if the perpendicular green
        // samples also support it. A flat patch never gains an overshoot.
        float support=max(max(l,r),max(u,d))-min(min(l,r),min(u,d));
        float pad=.16f*max(0.f,support-.0015f-1.5f*f.floorG);
        float gx=clamp(.5f*(l+r)+.25f*dx,min(l,r)-pad,max(l,r)+pad);
        float gy=clamp(.5f*(u+d)+.25f*dy,min(u,d)-pad,max(u,d)+pad);
        float ax=ex-.0005f,ay=ey-.0005f;
        float activity=min(ax,ay);
        float gate=.000733f+.65f*f.floorG+.11f*(l+r+u+d);
        float sigma=0;
        {
            sigma=bayerSigma(f,v,max(f.wb[chan(f,p)],max(f.wb.y,f.wb.w)));
            // In a flat patch, do not steer on small random gradients
            // or turn red/blue shot noise into green curvature.
            float detail=smoothstep(.5f*sigma,2.f*sigma+.0005f,support);
            gx=mix(.5f*(l+r),gx,detail);
            gy=mix(.5f*(u+d),gy,detail);
            ex+=sigma;ey+=sigma;gate+=2.f*sigma;
        }
        g=mix(gx,gy,ex*ex/(ex*ex+ey*ey));
        if(activity>gate && p.x>=2 && p.y>=2 && p.x<int(f.w)-2 && p.y<int(f.h)-2){
            float ps=12*v-2*(dx+dy);
            float gs=2*(l+r+u+d);
            float4 corners=0;
            for(int i=-1;i<=1;i+=2){
                for(int j=-1;j<=1;j+=2){
                    float corner=bayerTap(f,sensor,center+2*(i+j*pitch),own,norm);
                    ps+=corner;
                    corners[i+1+(j+1)/2]=corner;
                    gs+=bayerTap(f,sensor,center+i+2*j*pitch,h,norm)
                       +bayerTap(f,sensor,center+2*i+j*pitch,k,norm);
                }
            }
            float k=saturate((activity-gate)/gate)*saturate(3*(min(gs,ps)/max(.00001f,max(gs,ps))-.42f));
            g=mix(g,saturate(v*(gs+.000488f)/(ps+.000488f)),k);
            g=diagonalGreen(g,v,sigma,float2(l,r),float2(u,d),cx,cy,corners);
        }
    }

    return ushort2(round(saturate(float2(v,g))*65535.f));
}

// Return weighted chroma residual and mass for one pair of CFA sites.
// Penalise crossing diagonal edges in either luminance or chroma.
ALDER_PIXEL float2 chromaPair(ushort2 first,ushort2 second,float center,float range,bool diagonal){
    float2 a=float2(first)*(1.f/65535.f),b=float2(second)*(1.f/65535.f);
    float2 diff=float2(a.x-a.y,b.x-b.y);
    float2 weight=1.f/(range+abs(float2(a.y,b.y)-center));
    float2 pair=float2(dot(diff,weight),weight.x+weight.y);
    if(diagonal){
        float cost=abs(a.y-b.y)+.65f*abs(diff.x-diff.y);
        pair*=.18f+.82f*range/(range+cost);
    }
    return pair;
}
ALDER_PIXEL float3 developRAW(const Frame& f,const ushort2* plane,uint2 lane){
    uint2 pos=bayerSite(f,lane);
    int2 p=int2(pos);
    float2 vg=float2(plane[p.y*f.w+p.x])*(1.f/65535.f);
    float2 sum=0,weights=0;
    uint own=chan(f,p);
    if(p.x>0 && p.y>0 && pos.x+1<f.w && pos.y+1<f.h){
        uint j=pos.y*f.w+pos.x,w=f.w;
        float range=max(.002441f,f.floorG*(1.f+52.43f*vg.y));
        float sigma=0;
        {
            sigma=bayerSigma(f,vg.y,max(f.wb.x,f.wb.z));
            range=max(range,2.f*sigma);
        }
        if(own&1){
            float2 x=chromaPair(plane[j-1],plane[j+1],vg.y,range,false);
            float2 y=chromaPair(plane[j-w],plane[j+w],vg.y,range,false);
            if(p.x>=2 && p.y>=2 && p.x<int(f.w)-2 && p.y<int(f.h)-2){
                // Preserve the Bayer phase by stepping two rows/columns
                // away. These pairs can stay on an oblique edge even when
                // the immediate samples straddle it. Increase their share
                // for noisy samples, retaining the diagonal crossing cost.
                float extra=.2f+min(.35f,sigma*35.f);
                x+=extra*(chromaPair(plane[j-2*w-1],plane[j+2*w+1],vg.y,range,true)
                         +chromaPair(plane[j-2*w+1],plane[j+2*w-1],vg.y,range,true));
                y+=extra*(chromaPair(plane[j-w-2],plane[j+w+2],vg.y,range,true)
                         +chromaPair(plane[j-w+2],plane[j+w-2],vg.y,range,true));
            }
            bool redX=chan(f,p+int2(1,0))==0;
            sum=redX?float2(x.x,y.x):float2(y.x,x.x);
            weights=redX?float2(x.y,y.y):float2(y.y,x.y);
        }else{
            float2 diag=chromaPair(plane[j-w-1],plane[j+w+1],vg.y,range,true)
                       +chromaPair(plane[j-w+1],plane[j+w-1],vg.y,range,true);
            sum=float2(diag.x);weights=float2(diag.y);
        }
    }else{
    constexpr int radius=1;
    for(int y=-radius;y<=radius;y++)for(int x=-radius;x<=radius;x++){
        int2 q=p+int2(x,y);
        if(q.x<0||q.y<0||q.x>=int(f.w)||q.y>=int(f.h))continue;
        uint color=chan(f,q);
        if(color==own||(color&1))continue;
        float2 t=float2(plane[q.y*f.w+q.x])*(1.f/65535.f);
        float range=max(.002441f,f.floorG*(1+52.43f*vg.y));
        float a=1/((x*x+y*y)*(range+abs(t.y-vg.y)));
        float2 wt=color==0?float2(a,0):float2(0,a);
        sum+=wt*(t.x-t.y);weights+=wt;
    }
    }
    float2 rb=vg.y+sum/max(weights,1e-6f);
    float3 c=saturate(float3(own==0?vg.x:rb.x,vg.y,own==2?vg.x:rb.y));
    {
        // A channel clips at its own white-balanced ceiling. Estimate a lost
        // neutral channel from the non-clipped ones only if they agree. A
        // saturated red light on dark surroundings must remain red.
        float3 clipped=smoothstep(float3(f.headroom),float3(.999f),c/max(f.wb.xyz(),1.e-5f));
        if(clipped.x>0.f || clipped.y>0.f || clipped.z>0.f){
            float3 valid=1.f-clipped;
            float peak=max(c.x,max(c.y,c.z));
            float weight=dot(valid,float3(1.f));
            float estimate=(dot(c,valid)+.02f*peak)/(weight+.02f);
            float3 diff=(c-estimate)/max(estimate,1.e-4f);
            float agreement=1.f-smoothstep(.0025f,.065f,dot(valid,diff*diff)/max(weight,.02f));
            float neutral=smoothstep(.54f,.96f,min(c.x,min(c.y,c.z))/max(f.clipValue,1.e-4f));
            c+=neutral*agreement*clipped*max(estimate-c,0.f);
        }
        // The scene plane has the same byte budget as the old UNORM plane.
        // Preserve signed excursions through colour conversion and filtering.
        c=float3(dot(c,f.r0.xyz()),dot(c,f.r1.xyz()),dot(c,f.r2.xyz()));
    }
    return clamp(c,-4.f,4.f);
}

// Convert linear WIC sRGB samples to the Alder working space. ARQ already
// carries linear Rec.2020 samples. Never treat an embedded JPEG as RAW data.
ALDER_PIXEL float3 importLinear(const ushort* src,bool wide){
    const float3 c=float3(src[0],src[1],src[2])*(1.f/65535.f);
    if(wide)return c;
    return float3(dot(c,float3(.627452f,.329249f,.043299f)),
                  dot(c,float3(.069109f,.919531f,.011360f)),
                  dot(c,float3(.016398f,.088030f,.895572f)));
}

ALDER_PIXEL unsigned meter(float3 c){
    const uint3 t=uint3(round(saturate(c)*65535.f));
    return (t.x*17216u+t.y*44433u+t.z*3887u)>>24;
}

// Alder: compress extreme colours around a luminance axis, then restore the
// hue ray after mapping. Blend is symmetric across the neutral axis.
ALDER_PIXEL float3 mapDisplayColor(float3 c, const float* curve,bool extended){
    const float3 weights=float3(.2627f,.6780f,.0593f);
    float3 a=mix(c,float3(dot(c,weights)),.18f);
    // The curve is monotonic. Remap only the two extrema and recover
    // the middle channel along the source hue ray (no RGB-HSV round trip).
    float v=max(a.x,max(a.y,a.z)),floorValue=min(a.x,min(a.y,a.z));
    uint2 ix=uint2(round(clamp(float2(floorValue,v),0.f,extended?2.f:1.f)*65535.f));
    float peak=curve[ix.y],span=max(0.f,peak-curve[ix.x]);
    float sat=span/max(peak,1.e-8f);
    float lift=1.55f;
    if(extended){
        // Keep the achromatic axis stable. Avoid reinforcing weak shadow
        // chroma, retain coloured highlights until close to paper white.
        float chromatic=smoothstep(.025f,.24f,sat);
        lift=(.09f+.42f*chromatic)*smoothstep(.004f,.085f,peak)
             *(1.f-.64f*smoothstep(.56f,.97f,peak));
        float shoulder=smoothstep(.45f,.84f,peak)*(1.f-smoothstep(.88f,1.f,peak));
        span+=.075f*shoulder*chromatic*max(0.f,peak*(1.f-floorValue/max(v,1.e-8f))-span);
    }
    span*=1.f+lift*peak*(1.f-peak)*(1.f-sat);
    float3 formed=peak+(a-v)*(span/max(v-floorValue,1.e-8f));
    a=formed+(formed-dot(formed,weights))*(.105f/.82f);
    a=float3(dot(a,float3(1.66047916f,-.58765041f,-.07283903f)),
             dot(a,float3(-.12454959f,1.13291777f,-.00834818f)),
             dot(a,float3(-.01815063f,-.10058048f,1.11856325f)));
    float lo=min(a.x,min(a.y,a.z)),hi=max(a.x,max(a.y,a.z));
    float l=saturate(dot(a,float3(.2126f,.7152f,.0722f))),k=1;
    if(lo<.35f*l){
        float e=.35f*l-lo;
        k=(.65f*l+.35f*l*e/(.35f*l+e))/(l-lo);
    }
    if(hi>1)k=min(k,(1-l)/max(hi-l,1.e-8f));
    return saturate(l+k*(a-l));
}

// Build one guide entry per 8 x 8 sensor sites in signed linear light.
// Keep the luma variance to bound the influence of cells crossing an edge.
// An incomplete final cell replicates only valid pixels.
ALDER_PIXEL Cell chromaGuide(const Frame& f,const Cell* plane,uint2 cell){
    const float3 coeff=float3(.2627f,.6780f,.0593f);
    float4 total[8];
    // Pad within the edge cell only, with the same pairwise reduction
    // order across columns as the SIMD shuffle on the original backend.
    for(uint i=0;i<8;++i){
        const uint x=min(cell.x*8+i,f.w-1);
        float4 sum=0;
        for(uint j=0;j<8;++j){
            uint row=min(cell.y*8+j,f.h-1)*f.w;
            float3 rgb=plane[row+x].rgb();
            float y=dot(rgb,coeff);
            sum+=float4(rgb,y*y);
        }
        total[i]=sum;
    }
    float4 mean=(((total[0]+total[1])+(total[2]+total[3]))+
                 ((total[4]+total[5])+(total[6]+total[7])))*(1.f/64.f);
    float y=dot(mean.xyz(),coeff);
    return Cell(float4(mean.rb()-y,y,max(0.f,mean.w-y*y)));
}

// Non-negative, continuous quadratic B-spline weights. No jump where
// neighbouring guide cells meet. Compare against the first, local colour
// estimate instead of letting a single hot red or blue pixel set the gate.
ALDER_PIXEL float3 guideWeights(float x){
    return float3(.5f*(.5f-x)*(.5f-x),.75f-x*x,.5f*(.5f+x)*(.5f+x));
}
ALDER_PIXEL float3 cleanChroma(const Frame& f,const Cell* guide,int2 p,float3 c,float y,
                   float variance,float amount,float support,float& activity,float& local,
                   float& energyRatio){
    const float3 coeff=float3(.2627f,.6780f,.0593f);
    const float2 color=c.rb()-y;
    const int2 limit=int2((f.w-1)/8,(f.h-1)/8);
    const int2 cell=p/8;
    const float2 dist=float2(p-cell*8)*.125f-.4375f;
    const float3 wx=guideWeights(dist.x),wy=guideWeights(dist.y);
    const float inv=1.f/(variance*(89.f+11.f*smoothstep(3200.f,11200.f,float(f.ns)))+.000005f);
    float2 sum=0;
    float mass=0,energy=0,lumaDiff=0;

#if defined(__CUDACC__)
#pragma unroll
#endif
    for(int j=0;j<3;j++){
        int row=clamp(cell.y+j-1,0,limit.y)*(limit.x+1);

#if defined(__CUDACC__)
#pragma unroll
#endif
        for(int i=0;i<3;i++){
            float4 sample=guide[row+clamp(cell.x+i-1,0,limit.x)].values();
            float2 dc=sample.xy()-color;
            float dy=sample.z-y;
            float gate=1.f+inv*(dy*dy+.95f*dot(dc,dc)+.65f*sample.w);
            float area=wx[i]*wy[j];
            energy+=area*sample.w;
            float wt=area/(gate*gate);
            sum+=wt*dc;mass+=wt;lumaDiff-=wt*dy;
        }
    }
    // Relax the texture test at very high sensitivities to preserve fine lines.
    float tolerance=smoothstep(3200.f,12800.f,float(f.ns));
    energyRatio=energy/variance;
    activity=smoothstep(.48f,1.24f,energyRatio+.89f*tolerance);
    // Do not paint over a coloured hairline with its surroundings
    // when no guide sample has a plausible colour and luminance match.
    float coverage=smoothstep(.006f,.13f,mass);
    // Reuse the edge-aware guide for a wider band of contrast. If
    // no neighbouring tile agrees, fade out instead of drawing a halo.
    local=lumaDiff*(coverage/(mass+.04f));
    // Trust the guide more only when neighbouring cells agree in colour,
    // brightness and variance. A real line keeps the original centre weight.
    float flatMatch=f.chromaISO ? smoothstep(.18f,.72f,mass)*(1.f-support) : 0.f;
    float effective=mix(amount,.998f,flatMatch);
    float2 delta=sum*(effective*coverage/(mass+.018f-.016f*flatMatch+.085f*support));
    // Very weak colour differences in neutral flat fields can still
    // look mottled after lifting the shadows. Soft-threshold only within
    // the estimated colour noise floor. Keep lines and saturated hues.
    float2 residual=color+delta;
    float neutral=1.f-smoothstep(.02f,.55f,dot(residual,residual)/variance);
    delta-=residual*((.60f+.18f*tolerance)*neutral*flatMatch);
    // Constrain the correction to preserve the linear Rec.2020 luminance.
    return c+float3(delta.x,-dot(delta,coeff.rb())/coeff.y,delta.y);
}

// Reconstruction, denoising and capture sharpening all operate before the
// display curve. Keep the colour residual on the iso-luminance plane.
ALDER_PIXEL float3 scene3(const Frame& f,const Cell* plane,int2 p,const Cell* guide){
    const float3 coeff=float3(.2627f,.6780f,.0593f);
    float3 c=plane[p.y*f.w+p.x].rgb();
    float y=dot(c,coeff);
    uint sharp=f.sharp&255;
    if(f.chromaISO || f.nh || sharp){
        float g=f.wb.y;
        float variance=max(1.e-10f,f.noiseRead2*g*g+f.noiseShot*g*max(0.f,y));
        float sigma=sqrt(variance);
        float shadow=1.f-smoothstep(.012f,.155f,y);
        float2 chroma=0;
        float lw=1.f,first=0,second=0;
        float2 outer=0;
        // Separate range weights: colour noise is more correlated spatially
        // and can be averaged across a wider neighbourhood than fine texture.
        float4 axial=0,diagonal=0;
        float highISO=smoothstep(640.f,3200.f,float(f.ns));
        // Neighbouring demosaiced colours reuse CFA samples. Reduce the
        // centre bias before looking up the coarser colour field.
        float cw=.34f-.15f*highISO;
        float invColor=1.f/((48.f+47.f*highISO)*variance+.000006f);
        float invLuma=1.f/((11.f+11.f*highISO)*variance);
        // Compute clamped row/column offsets once. No per-tap 2D
        // indexing or border divergence for a partial SIMD group.
        const int w=int(f.w),h=int(f.h),at=p.y*w+p.x;
        const int l=-min(p.x,1),r=min(w-1-p.x,1);
        const int t=-min(p.y,1)*w,b=min(h-1-p.y,1)*w;
        const int taps[12]={l,r,t,b,t+l,t+r,b+l,b+r,-min(p.x,2),min(w-1-p.x,2),
                            -min(p.y,2)*w,min(h-1-p.y,2)*w};

#if defined(__CUDACC__)
#pragma unroll
#endif
        for(int j=0;j<12;j++){
            float3 d=plane[at+taps[j]].rgb()-c;
            float dy=dot(d,coeff);
            float3 dc=d-dy;
            float spatial=j<4?1.f:(j<8?.90f:.82f);
            float chromaNorm=(dy*dy+.10f*dot(dc,dc))*invColor;
            float wc=spatial/((1.f+chromaNorm)*(1.f+chromaNorm));
            chroma+=wc*dc.rb();cw+=wc;
            float wy=spatial/(1.f+dy*dy*invLuma);
            first+=wy*dy;second+=wy*dy*dy;lw+=wy;
            if(j<4)axial[j]=dy;
            if(j>=4 && j<8)diagonal[j-4]=dy;
            if(j>=8)outer[(j-8)/2]+=dy;
        }
        float mean=first/lw,spread=max(0.f,second/lw-mean*mean);
        // At low ISO there is less chroma averaging. Require support above
        // the residual noise floor before boosting low-contrast texture.
        float lowISO=1.f-smoothstep(320.f,900.f,float(f.ns));
        float relativeSpread=spread/variance;
        float texture=smoothstep(.64f+.12f*lowISO,2.85f,relativeSpread);
        // Repeated contrast along a line is unlikely to be shot noise.
        // Use the adjacent rows/columns to protect fine lines even when
        // signal variance alone is below the high-ISO smoothing threshold.
        float2 central=float2(axial.x-axial.y,axial.z-axial.w);
        float2 before=float2(diagonal.x-diagonal.y,diagonal.x-diagonal.z);
        float2 after=float2(diagonal.z-diagonal.w,diagonal.y-diagonal.w);
        float2 across=abs(central+.5f*(before+after))-.60f*abs(before-after);
        // At very high ISO, correlated line support survives longer than a
        // single site's SNR. Keep the stronger test for isolated pixels.
        float lineSigma=sigma*(1.f+.14f*lowISO-.20f*smoothstep(3200.f,12800.f,float(f.ns)));
        float edge=smoothstep(1.6f,4.3f,max(across.x,across.y)/lineSigma);
        // A narrow peak may have a vanishing first derivative. Test for
        // consistent curvature in the same three parallel lines too.
        float2 bend=float2(axial.x+axial.y,axial.z+axial.w);
        float2 side1=float2(diagonal.x+diagonal.y-2.f*axial.z,diagonal.x+diagonal.z-2.f*axial.x);
        float2 side2=float2(diagonal.z+diagonal.w-2.f*axial.w,diagonal.y+diagonal.w-2.f*axial.y);
        float2 ridge=min(abs(bend),min(side1*sign(bend),side2*sign(bend)));
        // Reduce the three neighbouring gradients and two side curvatures
        // before the guide gather. Only their consensus is needed afterwards.
        float2 sharedBend=max(float2(0),ridge);
        float2 consistent=max(float2(0),min(before*sign(central),after*sign(central)));
        // Check the curvature again one pixel farther out, using the two
        // samples *along* the ridge instead of the centre. A lone bright
        // pixel cancels out of this test, but a wider line still registers.
        float2 wide=outer-bend.yx();
        float2 repeated=sign(bend)*(.60f*wide)-.30f*abs(side1-side2);
        ridge=max(ridge,min(abs(bend),repeated));
        float line=smoothstep(.65f,2.35f-.22f*highISO,max(ridge.x,ridge.y)/lineSigma);
        float support=max(edge,line);
        // Do not mistake a short run of read noise near black for a
        // continuous contour. Full-strength edges survive this taper.
        float floorRisk=highISO*(1.f-smoothstep(.0007f,.007f,y));
        if(f.nh)support*=1.f-.44f*floorRisk*(1.f-.78f*support);
        float confidence=smoothstep(.10f,.78f,relativeSpread);
        texture=max(texture,support);
        // A central extremum with all eight neighbours on the same side can
        // be an isolated noisy site. A diagonal feature has at least one
        // supporting corner. Cap the test for bright points on a dark field.
        float2 axialLo=min(axial.xy(),axial.zw()),axialHi=max(axial.xy(),axial.zw());
        float lo=min(axialLo.x,axialLo.y),hi=max(axialHi.x,axialHi.y);
        float2 diagLo=min(diagonal.xy(),diagonal.zw()),diagHi=max(diagonal.xy(),diagonal.zw());
        float nearLo=min(lo,min(diagLo.x,diagLo.y)),nearHi=max(hi,max(diagHi.x,diagHi.y));
        float extremum=max(nearLo,-nearHi)/sigma;
        float speck=smoothstep(.28f,1.7f,extremum)*(1.f-support)
                   *(1.f-smoothstep(4.f,9.f,extremum));
        // Test the part the range filter would remove. Both ends of a
        // diameter must independently predict the sign of this detail.
        // Unlike an axial derivative this also works at the crest of a
        // diagonal strand. A single outlier has no such pair.
        float strand=0.f;
        if(f.nh && f.ns>=1600){
            float polarity=-sign(mean);
            float4 start=float4(axial.x,axial.z,diagonal.x,diagonal.y);
            float4 end=float4(axial.y,axial.w,diagonal.w,diagonal.z);
            float4 votes=min((start-mean)*polarity,(end-mean)*polarity);
            // Require the outer ring to predict the same orientation.
            // Each axis has two taps at radius two. For a diagonal,
            // compare the tangent pair to the crossing pair and to
            // the four axial taps at the same distance from the line.
            float2 diag=start.zw()+end.zw();
            float2 cross=diag-.5f*diag.yx()-.25f*(outer.x+outer.y);
            float4 witness=float4(outer-outer.yx(),cross)*(.37f*polarity);
            votes=min(votes,witness);
            float2 best=max(votes.xy(),votes.zw());
            strand=max(0.f,max(best.x,best.y));
        }
        float activity=1.f,local=0.f,energyRatio=0.f;
        if(f.chromaISO)c+=float3(chroma.x,-dot(chroma,coeff.rb())/coeff.y,chroma.y)*((.997f-.065f*texture+.003f*shadow)/cw);
        if(f.ns>=320 || f.chromaISO){
            float strength=f.chromaISO ? (.994f+.004f*highISO+.002f*shadow)*(1.f-.039f*support) : 0.f;
            c=cleanChroma(f,guide,p,c,y,variance,strength,support,activity,local,energyRatio);
        }
        // Look beyond a 3 x 3 peak before sharpening. A weak neighbourhood
        // surrounded by similarly weak patches is usually sensor grain.
        float flatField=(1.f-activity)*(1.f-.45f*confidence);
        support*=1.f-.25f*flatField;
        texture*=1.f-.25f*flatField;
        // Raise the luma weight in flat shadows only. At high ISO an isolated
        // outlier can look like texture but lacks parallel edge support.
        float isolated=(.75f+.25f*highISO)*(1.f-support)*(1.f-.52f*texture);
        // Trust a low contrast contour only where its polarity is supported
        // on adjacent scanlines. Keep the isolated-site gate independent.
        float contourWeight=highISO*smoothstep(.24f,.84f,support)*(.35f+.65f*activity);
        float flat=((1.f-texture)+.65f*isolated*texture)*(1.f-.35f*contourWeight);
        float correction=f.nh?mean*flat*min(1.f,.78f+.13f*shadow+.22f*isolated):0.f;
        if(f.nh){
            float unstructured=(1.f-support)*(1.f-(.70f-.35f*highISO)*support);
            // In a flat patch leave less of the centre sample in the local
            // estimate. Never divide by less than the sum of the neighbours.
            float attenuation=unstructured*(1.f-.64f*texture);
            float robustMean=first/(lw-.72f*attenuation);
            float blend=min(1.f,(.19f+.55f*highISO)*unstructured+.57f*speck);
            correction=mix(correction,robustMean,blend);
            correction=mix(correction,mean,.47f*floorRisk*(1.f-.93f*support));
            if(f.ns>=1600){
                // Shrink the denoising correction rather than adding an
                // unsharp mask. Never cross the original sample, and leave
                // isolated sites, deep blacks and hard edges alone.
                float gain=smoothstep(1400.f,4300.f,float(f.ns))*(1.f-floorRisk);
                float trusted=smoothstep(.035f,.40f,strand/sigma);
                float reliable=trusted*(1.f-speck)*(1.f-smoothstep(1.1f,3.f,relativeSpread));
                float recovered=min(.92f*strand,abs(correction));
                correction-=sign(correction)*recovered*(.77f*gain*reliable);
                // Only share the guide's broader estimate where the
                // surrounding tiles are quiet and agree with the local
                // filter. Limit that change to a fraction of a noise sigma.
                float quiet=(1.f-smoothstep(.07f,.97f,energyRatio))*(1.f-trusted)*(1.f-support);
                float shift=clamp(-local-correction,-.7f*sigma,.7f*sigma);
                correction+=.245f*gain*quiet*shift;
            }
        }
        if(sharp){
            // Two spatial scales, a noise gate and a bounded overshoot.
            // Distant contrast alone cannot sharpen an isolated speck.
            float nearSum=bend.x+bend.y,farSum=outer.x+outer.y;
            // Broaden contrast only on a supported edge.
            float detail=-.25f*mix(nearSum,farSum,.22f+.10f*support);
            float agreement=support*smoothstep(.56f,1.70f,abs(detail)/sigma);
            detail*=1.f+(.13f+.12f*highISO)*agreement;
            float gate=smoothstep(.28f,1.20f,abs(detail)/sigma)*texture*(1.f-.72f*isolated);
            // Check for a ridge or a sustained gradient.
            // An isolated grain has neither a shared sign nor parallel support.
            float sustained=saturate(max(consistent.x,consistent.y)/(2.6f*lineSigma));
            float edgeSupport=max(sustained*edge,line);
            float limit=.42f*sigma+(.016f+.052f*line+.012f*edge)*max(y,0.f);
            float delta=detail*(float(sharp)*(.0108f+.0045f*support))*gate;
            // Recover fine contrast perpendicular to a repeated narrow line.
            // Require matching curvature on the two parallel neighbours.
            // The boost fades before a hard edge, avoiding paired halos.
            float2 strength=smoothstep(float2(.42f),float2(1.62f),sharedBend/sigma);
            lo=min(0.f,lo);
            hi=max(0.f,hi);
            float strong=smoothstep(.035f,.14f,(hi-lo)/max(.25f,y));
            // At high ISO recover narrow stripes supported on three scanlines.
            // The consensus test rejects an isolated dark or bright site.
            float contour=smoothstep(2800.f,11200.f,float(f.ns))*(1.f-.45f*floorRisk);
            float structure=-dot(strength*sign(bend),sharedBend)*(1.f+2.85f*contour);
            delta+=structure*(float(sharp)*.00235f)*(.6f+.4f*confidence)*(.35f+.65f*activity)*(1.f-.78f*strong);
            // Restore the second derivative across a coherent contour.
            // The two parallel gradients must agree in polarity. A lone
            // hot pixel has no neighbours voting for it, and a ramp has
            // zero curvature. Taper before a hard edge clips or rings.
            float2 direction=smoothstep(float2(.65f),float2(2.4f),consistent/lineSigma);
            float crossing=dot(direction,bend);
            float reconstruction=-crossing*((.0026f+.0067f*highISO+.0035f*contour)*float(sharp))*edge*(1.f-.62f*strong);
            delta+=reconstruction*(.64f+.36f*activity);
            // Restore fine contrast only on a sustained line, suppressing
            // extra gain on isolated sites, especially in a flat field.
            // Parallel neighbours must agree on the edge direction.
            // Refuse isolated gradients and taper above large transitions.
            delta*=1.f+(.10f+.36f*highISO+.14f*contour)*edgeSupport*(1.f-.85f*strong)
                   -.9f*speck-.18f*flatField*(1.f-support);
            if(f.nh)delta*=1.f-.6f*floorRisk*(1.f-.72f*support);
            delta*=1.f+.34f*contourWeight*(1.f-strong)-.44f*highISO*(1.f-support)-.165f*(1.f-highISO);
            // Restrict local contrast to corroborated strokes outside
            // the noise floor, dark floor and bright highlight shoulder.
            float range=smoothstep(.55f,1.6f,abs(local)/sigma)*smoothstep(.002f,.028f,y);
            float vote=max(edgeSupport*support,.45f*texture*support)*range*(1.f-.65f*strong)*(1.f-speck);
            delta+=local*vote*(float(sharp)*.0037f)*(1.f-smoothstep(.36f,.75f,y));
            correction+=clamp(delta,lo*.40f-limit,hi*.40f+limit);
        }
        // A noisy green site in a dark saturated patch can form a black
        // pinhole after the display transform. Use the surrounding ring only
        // when all eight neighbours are lighter. Preserve single bright points,
        // continuous strokes and high-contrast one-pixel-wide dark lines.
        if(f.nh && f.ns>=1600){
            float risk=smoothstep(1400.f,6400.f,float(f.ns));
            float hole=smoothstep(.015f,.30f,nearLo/sigma)*risk;
            float excess=nearLo/max(y+sigma,.000001f);
            // A similar ring at all angles is stronger evidence than
            // a dark sample next to a single steep edge.
            float surrounded=smoothstep(.15f,.6f,nearLo/max(nearHi,1.e-6f));
            hole*=smoothstep(.02f,.23f,excess)*(1.f-smoothstep(4.f,10.f,excess)*(1.f-surrounded));
            float meanDelta=dot(axial+diagonal,float4(.125f));
            // A positive, agreeing ring supports a stronger floor. Only
            // raise a single-site minimum. No bright stars are suppressed.
            float recovered=min(meanDelta,(1.8f+.6f*surrounded)*nearLo);
            correction=mix(correction,max(correction,recovered),hole);
        }
        // In a flat coloured area the reconstructed chroma and luma
        // should fall together. A purely additive correction can drive
        // just one channel negative and turn a noisy shadow grey.
        if(f.chromaISO && f.nh && f.ns>=1600){
            float strength=(1.f-.76f*support)*smoothstep(1600.f,6400.f,float(f.ns));
            float scale=clamp(correction/max(y,1.5f*sigma),-.78f,.78f);
            // Damper applies to weak shadow colour only. Retain saturated
            // patches and contour colour in the presence of sensor noise.
            float3 tint=c-y;
            float weak=1.f-smoothstep(1.f,12.f,dot(tint,tint)/variance);
            float damper=.28f*weak*shadow*(1.f-.75f*support);
            c+=tint*strength*(scale-damper);
        }
        c+=correction;
    }
    // Bring only out-of-gamut colours back toward the neutral axis, without
    // clipping channels independently and rotating their hue.
    float low=min(c.x,min(c.y,c.z));
    if(low<0.f){
        float gray=max(0.f,dot(c,coeff));
        c=gray+(c-gray)*(gray/max(gray-low,1.e-8f));
    }
    return max(c,0.f);
}

ALDER_PIXEL uchar4 renderPixel(const Frame& f,float3 c,const float* curve,
                               const ushort* encode,uint2 pos){
    if(f.tone)c=mapDisplayColor(c,curve,true);
    uint3 i=(uint3)round(saturate(c)*65535);
    uint3 e=uint3(encode[i.x],encode[i.y],encode[i.z]);
    uint t=pos.x*0x9e3779b9u+pos.y*0x85ebca6bu;
    t=(t^(t>>16))*0x7feb352du;t=(t^(t>>15))*0x846ca68bu;t^=t>>16;
    float noise=(float(t&31)-float((t>>5)&31))/64.f;

    return uchar4(uchar3(clamp(floor(float3(e)/64.f+noise),0.f,255.f)),255);
}
ALDER_PIXEL uchar4 displayRAW(const Frame& f, const Cell* plane,const Cell* guide,
                               const float* curve,const ushort* encode,uint2 pos){
    uint2 p=(f.flip&4)?pos.yx():pos;
    if(f.flip&1)p.x=f.w-1-p.x;
    if(f.flip&2)p.y=f.h-1-p.y;
    const Cell scene(scene3(f,plane,int2(p),guide));
    return renderPixel(f,scene.rgb(),curve,encode,pos);
}

ALDER_PIXEL int luma(int3 c){return (77*c.x+150*c.y+29*c.z)>>8;}
// All lanes participate in both barriers, including the padded fringe.
ALDER_PIXEL bool protectShadows(const Frame& f){
    return f.nh && f.ns>=1600;
}
ALDER_PIXEL int3 repairShadow(const uchar4* pixels,int j,int stride,int3 c,uint iso,bool color,uint sharp){
    float3 sum=0;
    float4 axis,diag;
    float y=dot(float3(c),float3(.2126f,.7152f,.0722f));
    float hi=0.f;

#if defined(__CUDACC__)
#pragma unroll
#endif
    for(int k=0;k<8;++k){
        const int2 offsets[8]={int2(-1,0),int2(1,0),int2(0,-1),int2(0,1),
                               int2(-1,-1),int2(1,-1),int2(-1,1),int2(1,1)};
        int2 d=offsets[k];
        float3 n=float3(pixels[j+d.x+d.y*stride].xyz());
        float v=dot(n,float3(.2126f,.7152f,.0722f));
        if(k<4)axis[k]=v;else diag[k-4]=v;
        hi=max(hi,v);
        sum+=n;
    }
    // Two-pixel holes also occur because adjacent pixels share a
    // mosaic sample. The second lowest value rejects the darker partner.
    // Never extend the test across a supported stroke or a steep edge.
    float4 other=float4(axis.y,axis.w,diag.w,diag.z);
    float4 first=float4(axis.x,axis.z,diag.x,diag.y);
    float4 lesser=min(first,other),large=max(first,other);
    float2 pairLo=min(lesser.xy(),lesser.zw()),pairHi=max(lesser.xy(),lesser.zw());
    float lo=min(pairLo.x,pairLo.y);
    float2 opposite=min(large.xy(),large.zw());
    float lineFloor=min(opposite.x,opposite.y);
    float second=min(min(pairHi.x,pairHi.y),min(lineFloor,max(pairLo.x,pairLo.y)));
    float couple=smoothstep(12.f,27.f,second-y)*(1.f-smoothstep(24.f,80.f,hi-second));
    lo=mix(lo,second,couple);
    // A compact group of dark samples can share one noisy sensor site.
    // Require support from the bright side of all four opposing pairs.
    // A straight stroke has an opposite pair on the stroke itself.
    float group=smoothstep(14.f,38.f,lineFloor-y)*
                (1.f-smoothstep(18.f,58.f,hi-lineFloor));
    lo=mix(lo,lineFloor,.36f*group);
    float depth=lo-y;
    float weight=smoothstep(1200.f,4000.f,float(iso))*smoothstep(2.f,14.f,depth);
    float3 mean=sum*.125f;
    float agreement=1.f-smoothstep(24.f,78.f,hi-lo);
    float3 floorColor=mean*(lo/max(dot(mean,float3(.2126f,.7152f,.0722f)),1.f));
    float3 target=mix(floorColor,mean,.72f*agreement);
    // Smooth faint luminance fluctuations only in the near-black
    // output range. Preserve points of light, lettering and hard edges.
    float flat=1.f-smoothstep(12.f,36.f,hi-lo);
    float meanY=dot(mean,float3(.2126f,.7152f,.0722f));
    float toe=(1.f-smoothstep(10.f,32.f,max(meanY,y)))*flat;
    float minor=1.f-smoothstep(7.f,16.f,abs(meanY-y));
    // At high ISO, an isolated dark pixel next to an equally noisy
    // pair may only emerge after the adjacent pair has been restored.
    // Pull the dark tail gently towards the local mean, but only on
    // the unstructured side of the opposite-pair test.
    float tail=smoothstep(15.f,34.f,meanY-y)*(1.f-smoothstep(24.f,58.f,hi-lo));
    float tweak=(.74f*toe*minor+.46f*tail)*smoothstep(2400.f,9600.f,float(iso))*(meanY-y);
    // Reject chroma speckle in the display domain. A line
    // or saturated colour boundary has poor agreement with the ring.
    float3 value=float3(c);
    if(color){
        float3 chroma=(mean-meanY)-(value-y);
        float agree=1.f-smoothstep(256.f,2048.f,dot(chroma,chroma));
        float coherence=1.f-smoothstep(20.f,72.f,hi-lo);
        float strength=coherence*agree*smoothstep(1200.f,5450.f,float(iso));
        value+=chroma*(.96f*strength);
    }
    // Catch the bright counterpart of a one- or two-pixel impulse.
    // Require all four diameters to disagree with the centre. A thin
    // straight line has at least one supporting pair. Ignore highlights
    // well above their ring (e.y. stars), and taper at hard transitions.
    float2 bright=max(lesser.xy(),lesser.zw());
    float lineCeiling=max(bright.x,bright.y);
    float outside=y-max(lineCeiling,hi-9.f);
    float difference=abs(meanY-y);
    float impulse=smoothstep(5.f,21.f,outside)*(1.f-smoothstep(34.f,86.f,hi-min(pairLo.x,pairLo.y)));
    float certainty=impulse*smoothstep(3200.f,10000.f,float(iso))*(1.f-smoothstep(58.f,117.f,y-meanY));
    // Colour noise is particularly visible where the display curve
    // clips one channel. Only pull towards the local chroma when both
    // sides broadly agree in luma, and leave luma itself unchanged.
    if(color){
        float3 dc=(mean-meanY)-(value-y);
        float factor=(1.f-smoothstep(12.f,36.f,hi-lo))*(1.f-smoothstep(40.f,140.f,length(dc)));
        value+=dc*(.56f*factor*smoothstep(2600.f,9600.f,float(iso)));
    }
    // A dark, quiet patch can show small fluctuations even after
    // the linear noise estimate has settled. Reuse the display ring
    // only where both it and the centre agree. Ease back before
    // midtones, highlights, hard edges and isolated point lights.
    float quietShadow=flat*minor*(1.f-smoothstep(22.f,49.f,max(meanY,y)));
    float damping=.135f*quietShadow*smoothstep(1800.f,4600.f,float(iso));
    float3 lowPass=color ? mean-value : float3(meanY-y);
    value+=damping*lowPass;
    float3 repaired=mix(value+tweak,target,weight);
    // Preserve the colour of the ring on outliers in saturated regions.
    repaired=mix(repaired,mean,.74f*certainty*smoothstep(6.f,25.f,difference));
    // Near the tone curve toe a real transition may have lost its local
    // contrast. Restore only the interior of a supported edge, never the
    // extrema or impulse repairs. The gain follows the sharpening slider.
    float span=hi-min(pairLo.x,pairLo.y);
    float interior=smoothstep(1.f,8.f,min(y-lo,hi-y));
    float physical=min(max(abs(axis.x-axis.y),abs(axis.z-axis.w)),
                       max(abs(diag.x-diag.w),abs(diag.y-diag.z)));
    float reliable=smoothstep(14.f,42.f,physical)*(1.f-smoothstep(118.f,218.f,span));
    float enhance=interior*reliable*(float(sharp)*.0041f)*smoothstep(2400.f,10000.f,float(iso));
    repaired+=clamp(y-meanY,-15.f,15.f)*enhance;
    // Avoid false one-code colour changes from rounding channels
    // independently in smooth shadows. Phase-align their common offset
    // to green without changing the unquantized colour differences.
    if(color)repaired+=(round(repaired.y)-repaired.y)*(5.f*damping);
    // Replacing the lowest site of a pair can raise the floor above
    // the ring mean. Bound channels before histogram indexing.
    return int3(clamp(round(repaired),0.f,255.f));
}
// Work on the last few code values of colour noise after tone
// mapping, where they are most visible. Eight surrounding pixels
// determine the chroma residual. Reject strong transitions and
// project off the luma axis, leaving fine monochrome detail intact.
ALDER_PIXEL uchar4 smoothCodes(const uchar4* plane, uint idx,uint w,uchar4 c){
    float3 x=float3(c.xyz());
    float3 left=float3(plane[idx-1].xyz()),right=float3(plane[idx+1].xyz());
    float3 up=float3(plane[idx-w].xyz()),down=float3(plane[idx+w].xyz());
    float3 diagonal=float3(plane[idx-w-1].xyz())+float3(plane[idx-w+1].xyz())
        +float3(plane[idx+w-1].xyz())+float3(plane[idx+w+1].xyz());
    float3 d=(left+right+up+down)*.16f+diagonal*.09f-x;
    float3 contrast=max(abs(left-right),abs(up-down));
    float edge=max(contrast.x,max(contrast.y,contrast.z));
    float diff=max(abs(d.x),max(abs(d.y),abs(d.z)));
    float gate=saturate(1.4f-max(.055f*edge,.085f*diff));
    float3 change=d-dot(d,float3(.2126f,.7152f,.0722f));
    return uchar4(uchar3(clamp(round(x+change*(.97f*gate)),0.f,255.f)),255);
}
ALDER_PIXEL int3 finish(const Frame& f,const uchar4* plane,uint2 pos){
    const uint w=(f.flip&4)?f.h:f.w,h=(f.flip&4)?f.w:f.h;
    const uint j=pos.y*w+pos.x;
    int3 c(plane[j].xyz());
    if(pos.x && pos.y && pos.x+1<w && pos.y+1<h){
        if(protectShadows(f))
            c=repairShadow(plane,int(j),int(w),c,f.ns,f.chromaISO!=0,f.sharp&255);
        else if(f.chromaISO)c=int3(smoothCodes(plane,j,w,plane[j]).xyz());
    }
    return c;
}

ALDER_PIXEL void writeBGRA(uint8_t* out,int3 rgb){
    out[0]=uint8_t(rgb.z);out[1]=uint8_t(rgb.y);out[2]=uint8_t(rgb.x);out[3]=255;
}
} // namespace alder::pixel
