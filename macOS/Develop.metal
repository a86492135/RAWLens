// RawLens macOS (2026-12-22), adapted from src/develop.hlsl, GPL-3.0-only
#include <metal_stdlib>
using namespace metal;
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
uint chan(constant Frame& f,int2 p){
    uint k=f.xt ? uint(p.y%6)*6+uint(p.x%6) : (p.y&1)*2+(p.x&1);
    return f.phases[k];
}
uint signalAt(constant Frame& f,device const ushort* sensor,int2 p){
    return uint(max(0,int(sensor[(f.top+p.y)*f.pitch+f.left+p.x])-int(f.black[chan(f,p)])));
}
kernel void maximumRAW(constant Frame& f [[buffer(0)]], device const ushort* sensor [[buffer(1)]],
                       device atomic_uint* hist [[buffer(3)]],uint2 pos [[thread_position_in_grid]]) {
    uint v=signalAt(f,sensor,int2(pos));
    uint peak=simd_max(v);
    if(simd_is_first()) atomic_fetch_max_explicit(hist,peak,memory_order_relaxed);
}
float cfa(constant Frame& f, device const ushort* sensor,int2 p,float norm){
    p=int2(abs(p));
    p=min(p,2*int2(f.w-1,f.h-1)-p);
    return saturate(signalAt(f,sensor,p)*f.wb[chan(f,p)]*norm);
}
// Variance after applying the gain to the linear sample. The argument v
// already includes one factor of gain in the shot-noise term.
float bayerSigma(constant Frame& f,float v,float gain){
    return sqrt(gain*(gain*f.noiseRead2+v*f.noiseShot));
}
// At a sloping step, both axial estimates can cross the same edge. Pair
// adjacent greens on each side, then locate the measured red/blue sample
// between its two same-colour plateaus. Far corners must support that
// interpretation too, otherwise keep the texture estimate.
float diagonalGreen(float g,float v,float sigma,float2 lr,float2 ud,
                    float2 cx,float2 cy,float4 corners){
    float2 forward=abs(lr-ud)+abs(cx-cy),reverse=abs(lr-ud.yx)+abs(cx-cy.yx);
    bool down=forward.x+forward.y<reverse.x+reverse.y;
    float2 residual=down?forward:reverse;
    float2 greens=.5f*(lr+(down?ud:ud.yx));
    float2 sides=.5f*(cx+(down?cy:cy.yx));
    residual+=abs(sides-(down?corners.xw:corners.yz));
    float span=sides.y-sides.x,noise=.0005f+sigma;
    float t=saturate(.5f+(v-.5f*(sides.x+sides.y))*span/(span*span+4.f*noise*noise));
    float confidence=smoothstep(.35f,2.f,abs(span)/(residual.x+residual.y+3.f*noise));
    float nearest=min(abs(v-sides.x),abs(v-sides.y));
    confidence*=1.f-smoothstep(.02f,.16f,nearest/(abs(span)+noise));
    return mix(g,mix(greens.x,greens.y,t),confidence);
}
kernel void greenRAW(constant Frame& f [[buffer(0)]],device const ushort* sensor [[buffer(1)]],
        device ushort2* target [[buffer(2)]], device const uint* hist [[buffer(3)]],uint2 pos [[thread_position_in_grid]]){
    int2 p=int2(pos);
    float m=f.fixedWhite?f.white:float(hist[0]);
    float norm=1/(f.fixedWhite==0 && m>f.white*.75 && m<f.white?m:f.white);
    float v=cfa(f,sensor,p,norm),g=v;
    if((chan(f,p)&1)==0){
        if(f.xt){
            float value=0,weight=0;
             for(int axis=0;axis<4;++axis){
                int2 dir=int2(axis==1?0:1,axis==0?0:axis==3?-1:1);
                float2 pair=0,dist=0;
                 for(int side=0;side<2;side++){
                     for(int n=1;n<=3;n++){
                        int2 q=p+dir*(side?1:-1)*n;
                        if(any(q<0)||any(q>=int2(f.w,f.h)))break;
                        if(chan(f,q)==1){pair[side]=cfa(f,sensor,q,norm);dist[side]=n;break;}
                    }
                }
                float span=dist.x+dist.y;
                if(span>0){
                    bool both=dist.x*dist.y>0;
                    float est=both?dot(pair,dist.yx)/span:pair.x+pair.y;
                    float wt=1/(span*(both?.001465+abs(pair.x-pair.y):.125));
                    value+=est*wt;weight+=wt;
                }
            }
            if(weight>0)g=value/weight;
        }else{
            // Hamilton-Adams green reconstruction with a continuous direction weight.
            int2 x=int2(1,0),y=int2(0,1);
            float l=cfa(f,sensor,p-x,norm),r=cfa(f,sensor,p+x,norm),u=cfa(f,sensor,p-y,norm),d=cfa(f,sensor,p+y,norm);
            float2 cx=float2(cfa(f,sensor,p-2*x,norm),cfa(f,sensor,p+2*x,norm));
            float2 cy=float2(cfa(f,sensor,p-2*y,norm),cfa(f,sensor,p+2*y,norm));
            float dx=2*v-cx.x-cx.y,dy=2*v-cy.x-cy.y;
            float ex=abs(l-r)+abs(dx)+.0005,ey=abs(u-d)+abs(dy)+.0005;
            // Permit subpixel curvature only if the perpendicular green
            // samples also support it. A flat patch never gains an overshoot.
            float support=max(max(l,r),max(u,d))-min(min(l,r),min(u,d));
            float pad=.16f*max(0.f,support-.0015f-1.5f*f.floorG);
            float gx=clamp(.5*(l+r)+.25*dx,min(l,r)-pad,max(l,r)+pad);
            float gy=clamp(.5*(u+d)+.25*dy,min(u,d)-pad,max(u,d)+pad);
            float ax=ex-.0005,ay=ey-.0005;
            float activity=min(ax,ay);
            float gate=.000733+.65*f.floorG+.11*(l+r+u+d);
            float sigma=0;
            if(f.engine3!=0){
                sigma=bayerSigma(f,v,max(f.wb[chan(f,p)],max(f.wb.y,f.wb.w)));
                // In a flat patch, do not steer on small random gradients
                // or turn red/blue shot noise into green curvature.
                float detail=smoothstep(.5f*sigma,2.f*sigma+.0005f,support);
                gx=mix(.5f*(l+r),gx,detail);
                gy=mix(.5f*(u+d),gy,detail);
                ex+=sigma;ey+=sigma;gate+=2.f*sigma;
            }
            g=mix(gx,gy,ex*ex/(ex*ex+ey*ey));
            if(activity>gate && all(p>=2) && all(p<int2(f.w,f.h)-2)){
                float ps=12*v-2*(dx+dy);
                float gs=2*(l+r+u+d);
                float4 corners=0;
                for(int i=-1;i<=1;i+=2){
                    for(int j=-1;j<=1;j+=2){
                        float corner=cfa(f,sensor,p+2*i*x+2*j*y,norm);
                        ps+=corner;
                        if(f.engine3!=0)corners[i+1+(j+1)/2]=corner;
                        gs+=cfa(f,sensor,p+i*x+2*j*y,norm)+cfa(f,sensor,p+2*i*x+j*y,norm);
                    }
                }
                float k=saturate((activity-gate)/gate)*saturate(3*(min(gs,ps)/max(.00001,max(gs,ps))-.42));
                g=mix(g,saturate(v*(gs+.000488)/(ps+.000488)),k);
                if(f.engine3!=0)g=diagonalGreen(g,v,sigma,float2(l,r),float2(u,d),cx,cy,corners);
            }
        }
    }

    target[p.y*f.w+p.x]=ushort2(round(saturate(float2(v,g))*65535.f));
}
float3 matmul(float3x3 m,float3 v){return v*m;}
float3 hsv(float3 a){
    float v=max(a.r,max(a.g,a.b)),diff=v-min(a.r,min(a.g,a.b));
    if(diff<1e-8)return float3(0,0,v);
    float hue=(v==a.r?(a.g-a.b)/diff:v==a.g?2+(a.b-a.r)/diff:4+(a.r-a.g)/diff);
    return float3(fract(hue/6),diff/v,v);
}
float3 rgb(float3 c){
    return c.z*mix(float3(1.0),saturate(abs(fract(c.x+float3(0,2./3.,1./3.))*6-3)-1),c.y);
}

// Return weighted chroma residual and mass for one pair of CFA sites.
// Penalise crossing diagonal edges in either luminance or chroma.
float2 chromaPair(ushort2 first,ushort2 second,float center,float range,bool diagonal){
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
kernel void developRAW(constant Frame& f [[buffer(0)]],device const ushort2* plane [[buffer(1)]],
        device ushort4* target [[buffer(2)]],device atomic_uint* hist [[buffer(3)]],uint2 pos [[thread_position_in_grid]]){
    int2 p=int2(pos);
    float2 vg=float2(plane[p.y*f.w+p.x])*(1.f/65535.f);
    float2 sum=0,weights=0;
    uint own=chan(f,p);
    if(!f.xt && p.x>0 && p.y>0 && pos.x+1<f.w && pos.y+1<f.h){
        uint j=pos.y*f.w+pos.x,w=f.w;
        float range=max(.002441f,f.floorG*(1.f+52.43f*vg.y));
        float sigma=0;
        if(f.engine3!=0){
            sigma=bayerSigma(f,vg.y,max(f.wb.x,f.wb.z));
            range=max(range,2.f*sigma);
        }
        if(own&1){
            float2 x=chromaPair(plane[j-1],plane[j+1],vg.y,range,false);
            float2 y=chromaPair(plane[j-w],plane[j+w],vg.y,range,false);
            if(f.engine3!=0 && all(p>=2) && all(p<int2(f.w,f.h)-2)){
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
    int radius=f.xt?3:1;
    for(int y=-radius;y<=radius;y++)for(int x=-radius;x<=radius;x++){
        int2 q=p+int2(x,y);
        if(any(q<0)||any(q>=int2(f.w,f.h)))continue;
        uint color=chan(f,q);
        if(color==own||(color&1))continue;
        float2 t=float2(plane[q.y*f.w+q.x])*(1.f/65535.f);
        float range=f.xt?.002441:max(.002441,f.floorG*(1+52.43*vg.y));
        float a=1/((x*x+y*y)*(range+abs(t.y-vg.y)));
        float2 wt=color==0?float2(a,0):float2(0,a);
        sum+=wt*(t.x-t.y);weights+=wt;
    }
    }
    float2 rb=vg.y+sum/max(weights,1e-6);
    float3 c=saturate(float3(own==0?vg.x:rb.x,vg.y,own==2?vg.x:rb.y));
    if(f.engine3){
        // A channel clips at its own white-balanced ceiling. Estimate a lost
        // neutral channel from the non-clipped ones only if they agree. A
        // saturated red light on dark surroundings must remain red.
        float3 clipped=smoothstep(float3(f.headroom),float3(.999f),c/max(f.wb.xyz,1.e-5f));
        if(any(clipped>0.f)){
            float3 valid=1.f-clipped;
            float peak=max(c.r,max(c.g,c.b));
            float weight=dot(valid,float3(1.f));
            float estimate=(dot(c,valid)+.02f*peak)/(weight+.02f);
            float3 diff=(c-estimate)/max(estimate,1.e-4f);
            float agreement=1.f-smoothstep(.0025f,.065f,dot(valid,diff*diff)/max(weight,.02f));
            float neutral=smoothstep(.54f,.96f,min(c.r,min(c.g,c.b))/max(f.clipValue,1.e-4f));
            c+=neutral*agreement*clipped*max(estimate-c,0.f);
        }
        // The scene plane has the same byte budget as the old UNORM plane.
        // Preserve signed excursions through colour conversion and filtering.
        c=float3(dot(c,f.r0.xyz),dot(c,f.r1.xyz),dot(c,f.r2.xyz));
        target[p.y*f.w+p.x]=as_type<ushort4>(half4(half3(clamp(c,-4.f,4.f)),1.h));
    }else{
    if(max(c.x,max(c.y,c.z))>f.clipValue){
        float3 cc=min(c,f.clipValue);
        float avg=dot(c,float3(1./3.));
        float3 d=c-avg,dc=cc-dot(cc,float3(1./3.));
        // Neutralise clipped whites progressively, retaining colour in
        // highlights where just one channel is near saturation.
        float3 recovered=avg+d*sqrt(dot(dc,dc)/max(1e-12,dot(d,d)));
        float low=min(c.x,min(c.y,c.z));
        float protection=smoothstep(.34f*f.clipValue,.96f*f.clipValue,low);
        c=mix(c,recovered,.45f+.55f*protection);
    }
    c=saturate(float3(dot(c,f.r0.xyz),dot(c,f.r1.xyz),dot(c,f.r2.xyz)));

    target[p.y*f.w+p.x]=ushort4(ushort3(round(c*65535.f)),65535);
    }
    if(f.tone && ((pos.x|pos.y)&3)==0){
        uint3 t=uint3(round(saturate(c)*65535));
        atomic_fetch_add_explicit(hist+((t.x*17216u+t.y*44433u+t.z*3887u)>>24),1,memory_order_relaxed);
    }
}
float3 agx(float3 c, device const float* curve,bool extended){
    float3 a=matmul(float3x3(.85662715,.09512124,.04825161,.13731897,.76124199,.10143904,.11189821,.07679942,.81130237),c);
    // The curve is monotonic. Remap only the two extrema and recover
    // the middle channel along the source hue ray (no RGB-HSV round trip).
    float v=max(a.r,max(a.g,a.b)),floorValue=min(a.r,min(a.g,a.b));
    uint2 ix=uint2(round(clamp(float2(floorValue,v),0.f,extended?2.f:1.f)*65535.f));
    float peak=curve[ix.y],span=max(0.f,peak-curve[ix.x]);
    float sat=span/max(peak,1.e-8f);
    float lift=1.55f;
    if(extended){
        // Keep the achromatic axis stable. Avoid reinforcing weak shadow
        // chroma, retain coloured highlights until close to paper white.
        float chromatic=smoothstep(.025f,.24f,sat);
        lift=(.16f+.61f*chromatic)*smoothstep(.004f,.085f,peak)
             *(1.f-.64f*smoothstep(.56f,.97f,peak));
        float shoulder=smoothstep(.45f,.84f,peak)*(1.f-smoothstep(.88f,1.f,peak));
        span+=.075f*shoulder*chromatic*max(0.f,peak*(1.f-floorValue/max(v,1.e-8f))-span);
    }
    span*=1.f+lift*peak*(1.f-peak)*(1.f-sat);
    float3 formed=peak+(a-v)*(span/max(v-floorValue,1.e-8f));
    a=matmul(float3x3(1.12710058,-.11060664,-.01649394,-.14132976,1.15782370,-.01649394,-.14132976,-.11060664,1.25193641),formed);
    a=matmul(float3x3(1.66047916,-.58765041,-.07283903,-.12454959,1.13291777,-.00834818,-.01815063,-.10058048,1.11856325),a);
    float lo=min(a.r,min(a.g,a.b)),hi=max(a.r,max(a.g,a.b));
    float l=saturate(dot(a,float3(.2126,.7152,.0722))),k=1;
    if(lo<.35*l){
        float e=.35*l-lo;
        k=(.65*l+.35*l*e/(.35*l+e))/(l-lo);
    }
    if(hi>1)k=min(k,(1-l)/max(hi-l,1.e-8f));
    return saturate(l+k*(a-l));
}

// Gather chroma in linear Rec.2020 before applying the AgX curve.
constant int2 offsets[12]={
    int2(-1,0),int2(1,0),int2(0,-1),int2(0,1),
    int2(-1,-1),int2(1,-1),int2(-1,1),int2(1,1),
    int2(-2,0),int2(2,0),int2(0,-2),int2(0,2)
};
float3 cleanLinear(constant Frame& f,device const ushort4* plane,int2 p,float3 c){
    const float3 coeff=float3(.2627f,.6780f,.0593f);
    float y=dot(c,coeff);
    float strength=saturate(sqrt(float(f.ns)/6400.f));
    float shadow=1.f-smoothstep(.01f,.24f,y);
    float sigma=(.0115f+.083f*strength)*sqrt(y+.012f);
    float inv=1.f/(sigma*sigma);
    float3 delta=0;
    float mass=1,first=0,second=0;
    int taps=f.ns<400 && y>.1f?8:12;
    for(int j=0;j<taps;j++){
        int2 q=clamp(p+offsets[j],int2(0),int2(f.w-1,f.h-1));
        float3 d=float3(plane[q.y*f.w+q.x].rgb)*(1.f/65535.f)-c;
        float dy=dot(d,coeff);
        float3 dc=d-dy;
        float r=1.f+inv*(dy*dy+.12f*dot(dc,dc));
        float wt=(j<4?1.f:(j<8?.8f:.62f))/(r*r);
        delta+=wt*dc;mass+=wt;
        first+=wt*dy;second+=wt*dy*dy;
    }
    delta*=f.chromaISO ? min(1.f,.48f+.63f*strength+.34f*shadow)/mass : 0.f;
    // Estimate variance relative to the centre to avoid cancellation.
    // Suppress residual sensor noise before lifting shadows with the tone curve.
    // Attenuate only when the local spread is near the ISO-dependent noise floor.
    if(f.nh){
        float mean=first/mass,variance=max(0.f,second/mass-mean*mean);
        float noise2=(.035f+.055f*strength)*sigma*sigma;
        float confidence=noise2/(noise2+variance);
        delta+=mean*confidence*(.22f+.27f*shadow+.26f*strength);
    }
    // Reduce the correction uniformly if it would clip any channel.
    float3 room=select(c,1.f-c,delta>0.f);
    float3 ratio=room/max(abs(delta),1.e-9f);
    ratio=select(ratio,float3(1.f),abs(delta)<1.e-9f);
    return c+delta*min(1.f,min(ratio.r,min(ratio.g,ratio.b)));
}

// Build one guide entry per 8 x 8 sensor sites in signed linear light.
// Keep the luma variance to bound the influence of cells crossing an edge.
// An incomplete final cell replicates only valid pixels.
kernel void chromaGuide(constant Frame& f [[buffer(0)]],device const ushort4* plane [[buffer(1)]],
                        device half4* guide [[buffer(2)]],uint2 pos [[thread_position_in_grid]]){
    const float3 coeff=float3(.2627f,.6780f,.0593f);
    uint2 start=pos*8;
    float3 sum=0;float second=0;
    for(uint j=0;j<8;j++){
        uint row=min(start.y+j,f.h-1)*f.w;
        for(uint i=0;i<8;i++){
            float3 rgb=float3(as_type<half4>(plane[row+min(start.x+i,f.w-1)]).xyz);
            float y=dot(rgb,coeff);
            sum+=rgb;second+=y*y;
        }
    }
    float3 mean=sum*(1.f/64.f);
    float y=dot(mean,coeff);
    guide[pos.y*((f.w+7)/8)+pos.x]=half4(half2(mean.rb-y),half(y),half(max(0.f,second/64.f-y*y)));
}

// Non-negative, continuous quadratic B-spline weights. No jump where
// neighbouring guide cells meet. Compare against the first, local colour
// estimate instead of letting a single hot red or blue pixel set the gate.
float3 guideWeights(float x){
    return float3(.5f*(.5f-x)*(.5f-x),.75f-x*x,.5f*(.5f+x)*(.5f+x));
}
float3 cleanChroma(constant Frame& f,device const half4* guide,int2 p,float3 c,float y,
                   float variance,float amount,float support,thread float& activity){
    const float3 coeff=float3(.2627f,.6780f,.0593f);
    const float2 color=c.rb-y;
    const int2 limit=int2((f.w-1)/8,(f.h-1)/8);
    const int2 cell=p/8;
    const float2 dist=float2(p-cell*8)*.125f-.4375f;
    const float3 wx=guideWeights(dist.x),wy=guideWeights(dist.y);
    const float inv=1.f/(variance*32.f+.0000015f);
    float2 sum=0;
    float mass=0,energy=0;
    #pragma unroll
    for(int j=0;j<3;j++){
        int row=clamp(cell.y+j-1,0,limit.y)*(limit.x+1);
        #pragma unroll
        for(int i=0;i<3;i++){
            float4 sample=float4(guide[row+clamp(cell.x+i-1,0,limit.x)]);
            float2 dc=sample.xy-color;
            float dy=sample.z-y;
            float gate=1.f+inv*(dy*dy+.95f*dot(dc,dc)+.65f*sample.w);
            float area=wx[i]*wy[j];
            energy+=area*sample.w;
            float wt=area/(gate*gate);
            sum+=wt*dc;mass+=wt;
        }
    }
    // Relax the texture test at very high sensitivities to preserve fine lines.
    float tolerance=smoothstep(3200.f,12800.f,float(f.ns));
    activity=smoothstep(.48f,1.24f,energy/variance+1.05f*tolerance);
    // Do not paint over a coloured hairline with its surroundings
    // when no guide sample has a plausible colour and luminance match.
    float coverage=smoothstep(.035f,.28f,mass);
    float2 delta=sum*(amount*coverage/(mass+.028f+.17f*support));
    // Constrain the correction to preserve the linear Rec.2020 luminance.
    return c+float3(delta.x,-dot(delta,coeff.rb)/coeff.g,delta.y);
}

// Reconstruction, denoising and capture sharpening all operate before the
// display curve. Keep the colour residual on the iso-luminance plane.
float3 scene3(constant Frame& f,device const ushort4* plane,int2 p,device const half4* guide){
    const float3 coeff=float3(.2627f,.6780f,.0593f);
    float3 c=float3(as_type<half4>(plane[p.y*f.w+p.x]).xyz);
    float y=dot(c,coeff);
    uint sharp=f.sharp&255;
    if(f.chromaISO || f.nh || sharp){
        float g=f.wb.g;
        float variance=max(1.e-10f,f.noiseRead2*g*g+f.noiseShot*g*max(0.f,y));
        float sigma=sqrt(variance);
        float shadow=1.f-smoothstep(.012f,.155f,y);
        float3 chroma=0;
        float lw=1.f,first=0,second=0;
        float2 outer=0;
        float lo=0,hi=0;
        // Separate range weights: colour noise is more correlated spatially
        // and can be averaged across a wider neighbourhood than fine texture.
        float4 axial=0,diagonal=0;
        float highISO=smoothstep(640.f,3200.f,float(f.ns));
        // Neighbouring demosaiced colours reuse CFA samples. Reduce the
        // centre bias before looking up the coarser colour field.
        float cw=.65f-.37f*highISO;
        float invColor=1.f/((36.f+17.f*highISO)*variance+.000006f);
        float invLuma=1.f/((11.f+6.f*highISO)*variance);
        bool rim=any(p<2) || any(p>=int2(f.w,f.h)-2);
        #pragma unroll
        for(int j=0;j<12;j++){
            int2 q=p+offsets[j];
            if(rim)q=clamp(q,int2(0),int2(f.w-1,f.h-1));
            float3 d=float3(as_type<half4>(plane[q.y*f.w+q.x]).xyz)-c;
            float dy=dot(d,coeff);
            float3 dc=d-dy;
            float spatial=j<4?1.f:(j<8?.90f:.82f);
            float chromaNorm=(dy*dy+.10f*dot(dc,dc))*invColor;
            float wc=spatial/((1.f+chromaNorm)*(1.f+chromaNorm));
            chroma+=wc*dc;cw+=wc;
            float wy=spatial/(1.f+dy*dy*invLuma);
            first+=wy*dy;second+=wy*dy*dy;lw+=wy;
            if(j<4){axial[j]=dy;lo=min(lo,dy);hi=max(hi,dy);}
            if(j>=4 && j<8)diagonal[j-4]=dy;
            if(j>=8)outer[(j-8)/2]+=dy;
        }
        float mean=first/lw,spread=max(0.f,second/lw-mean*mean);
        // At low ISO there is less chroma averaging. Require support above
        // the residual noise floor before boosting low-contrast texture.
        float lowISO=1.f-smoothstep(320.f,900.f,float(f.ns));
        float texture=smoothstep(.64f+.12f*lowISO,2.85f,spread/variance);
        // Repeated contrast along a line is unlikely to be shot noise.
        // Use the adjacent rows/columns to protect fine lines even when
        // signal variance alone is below the high-ISO smoothing threshold.
        float2 central=float2(axial.x-axial.y,axial.z-axial.w);
        float2 before=float2(diagonal.x-diagonal.y,diagonal.x-diagonal.z);
        float2 after=float2(diagonal.z-diagonal.w,diagonal.y-diagonal.w);
        float2 across=abs(central+.5f*(before+after))-.60f*abs(before-after);
        // At very high ISO, correlated line support survives longer than a
        // single site's SNR. Keep the stronger test for isolated pixels.
        float lineSigma=sigma*(1.f+.14f*lowISO-.17f*smoothstep(3200.f,12800.f,float(f.ns)));
        float edge=smoothstep(1.6f,4.3f,max(across.x,across.y)/lineSigma);
        // A narrow peak may have a vanishing first derivative. Test for
        // consistent curvature in the same three parallel lines too.
        float2 bend=float2(axial.x+axial.y,axial.z+axial.w);
        float2 side1=float2(diagonal.x+diagonal.y-2.f*axial.z,diagonal.x+diagonal.z-2.f*axial.x);
        float2 side2=float2(diagonal.z+diagonal.w-2.f*axial.w,diagonal.y+diagonal.w-2.f*axial.y);
        float2 ridge=min(abs(bend),min(side1*sign(bend),side2*sign(bend)));
        // Check the curvature again one pixel farther out, using the two
        // samples *along* the ridge instead of the centre. A lone bright
        // pixel cancels out of this test, but a wider line still registers.
        float2 wide=outer-bend.yx;
        float2 repeated=sign(bend)*(.60f*wide)-.30f*abs(side1-side2);
        ridge=max(ridge,min(abs(bend),repeated));
        float line=smoothstep(.65f,2.35f,max(ridge.x,ridge.y)/lineSigma);
        float support=max(edge,line);
        float confidence=smoothstep(.10f,.78f,spread/variance);
        texture=max(texture,support);
        float activity=1.f;
        if(f.chromaISO)c+=chroma*((.99f-.07f*texture+.01f*shadow)/cw);
        if(f.ns>=320){
            float strength=f.chromaISO ? (.94f+.045f*highISO+.01f*shadow)*(1.f-.09f*support) : 0.f;
            c=cleanChroma(f,guide,p,c,y,variance,strength,support,activity);
        }
        // Look beyond a 3 x 3 peak before sharpening. A weak neighbourhood
        // surrounded by similarly weak patches is usually sensor grain.
        float flatField=(1.f-activity)*(1.f-.45f*confidence);
        support*=1.f-.25f*flatField;
        texture*=1.f-.25f*flatField;
        // Raise the luma weight in flat shadows only. At high ISO an isolated
        // outlier can look like texture but lacks parallel edge support.
        float isolated=(.75f+.25f*highISO)*(1.f-support)*(1.f-.52f*texture);
        float flat=(1.f-texture)+.65f*isolated*texture;
        float correction=f.nh?mean*flat*min(1.f,.76f+.13f*shadow+.22f*isolated):0.f;
        if(f.nh){
            float unstructured=(1.f-support)*(1.f-.70f*support);
            correction=mix(correction,mean,(.06f+.08f*highISO)*unstructured);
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
            float limit=.42f*sigma+(.016f+.046f*line)*max(y,0.f);
            float delta=detail*(float(sharp)*(.0115f+.0038f*support))*gate;
            // Recover fine contrast perpendicular to a repeated narrow line.
            // Require matching curvature on the two parallel neighbours.
            // The boost fades before a hard edge, avoiding paired halos.
            float2 sharedBend=max(0.f,min(abs(bend),min(side1*sign(bend),side2*sign(bend))));
            float2 strength=smoothstep(float2(.42f),float2(1.62f),sharedBend/sigma);
            float strong=smoothstep(.035f,.14f,(hi-lo)/max(.25f,y));
            float structure=-dot(strength*sign(bend),sharedBend);
            delta+=structure*(float(sharp)*.00235f)*(.6f+.4f*confidence)*(.35f+.65f*activity)*(1.f-.78f*strong);
            // Restore the second derivative across a coherent contour.
            // The two parallel gradients must agree in polarity. A lone
            // hot pixel has no neighbours voting for it, and a ramp has
            // zero curvature. Taper before a hard edge clips or rings.
            float2 consistent=max(float2(0),min(before*sign(central),after*sign(central)));
            float2 direction=smoothstep(float2(.65f),float2(2.4f),consistent/lineSigma);
            float crossing=dot(direction,bend);
            float reconstruction=-crossing*(.0047f*float(sharp))*edge*(1.f-.62f*strong);
            delta+=reconstruction*(.64f+.36f*activity);
            correction+=clamp(delta,lo*.40f-limit,hi*.40f+limit);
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

// Match correctDcp() on the CPU. DCP triplets have a 12-byte stride.
// Interpolate hue cyclically and clamp the final saturation interval.
float3 cameraMap(float3 c,device const packed_float3* table,uint2 size,bool extended){
    float3 a=matmul(float3x3(.83518868,.04882602,.11598230,
                            .05401351,.92892942,.01705908,
                            -.00234574,.03631857,.96602617),c);
    float3 t=hsv(max(a,0.f));
    if(t.y<1.e-5f || t.z<=0.f)return c;
    float x=fract(t.x)*float(size.x),y=saturate(t.y)*float(size.y-1u);
    uint h=uint(x)%size.x,s=min(uint(y),size.y-2u);
    uint l=h*size.y+s,r=((h+1u)%size.x)*size.y+s;
    float3 left=mix(float3(table[l]),float3(table[l+1]),y-float(s));
    float3 right=mix(float3(table[r]),float3(table[r+1]),y-float(s));
    float3 v=mix(left,right,fract(x));
    a=rgb(float3(fract(t.x+v.x/360.f),saturate(t.y*v.y),max(0.f,t.z*v.z)));
    return clamp(matmul(float3x3(1.20065165,-.05751195,-.14313612,
                                    -.06991487,1.08060077,-.01068829,
                                    .00554397,-.04076575,1.03522291),a),0.f,extended?2.f:1.f);
}
inline uchar4 renderPixel(constant Frame& f,float3 c,device const float* curve,
        device const ushort* encode,device const packed_float3* profile,uint2 dimensions,uint2 pos){
    if(dimensions.x)c=cameraMap(c,profile,dimensions,f.engine3!=0);
    if(f.tone)c=agx(c,curve,f.engine3!=0);
    uint3 i=(uint3)round(saturate(c)*65535);
    uint3 e=uint3(encode[i.x],encode[i.y],encode[i.z]);
    uint t=pos.x*0x9e3779b9u+pos.y*0x85ebca6bu;
    t=(t^(t>>16))*0x7feb352du;t=(t^(t>>15))*0x846ca68bu;t^=t>>16;
    float noise=(float(t&31)-float((t>>5)&31))/64.f;

    return uchar4(uchar3(clamp(floor(float3(e)/64.+noise),0.f,255.f)),255);
}
kernel void displayRAW(constant Frame& f [[buffer(0)]],device const ushort4* plane [[buffer(1)]],
        device uchar4* target [[buffer(2)]], device const float* curve [[buffer(4)]],
        device const ushort* encode [[buffer(5)]],device const packed_float3* profile [[buffer(6)]],
        constant uint2& dimensions [[buffer(7)]],device const half4* guide [[buffer(8)]],uint2 pos [[thread_position_in_grid]]){
    uint2 p=(f.flip&4)?pos.yx:pos;
    if(p.x>=f.w||p.y>=f.h)return;
    if(f.flip&1)p.x=f.w-1-p.x;
    if(f.flip&2)p.y=f.h-1-p.y;
    float3 c;
    if(f.engine3)c=float3(half3(scene3(f,plane,int2(p),guide)));
    else{
        c=float3(plane[p.y*f.w+p.x].rgb)*(1.f/65535.f);
        if(f.chromaISO || f.nh)c=cleanLinear(f,plane,int2(p),c);
    }
    target[pos.y*((f.flip&4)?f.h:f.w)+pos.x]=renderPixel(f,c,curve,encode,profile,dimensions,pos);
}
int luma(int3 c){return (77*c.r+150*c.g+29*c.b)>>8;}
// All lanes participate in both barriers, including the padded fringe.
inline void writeTile(uint tid,uint2 pos,uint w,uint h,int3 c,
        threadgroup uchar4* tile,threadgroup atomic_uint* localBins,
        device uchar4* target,device atomic_uint* hist,device uchar4* fit,uint makeFit){
    for(uint i=tid;i<1024;i+=256) atomic_store_explicit(localBins+i,0,memory_order_relaxed);
    threadgroup_barrier(mem_flags::mem_threadgroup);
    if(pos.x<w && pos.y<h){
        uint j=pos.y*w+pos.x;
        const uchar4 pixel=uchar4(uchar3(c.bgr),255);
        target[j]=pixel;
        if(makeFit)tile[tid]=pixel;
        int4 bin=int4(c,luma(c));
        for(int k=0;k<4;k++)atomic_fetch_add_explicit(localBins+k*256+bin[k],1,memory_order_relaxed);
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);
    // Each group is 16x16. A 2x2 cell never crosses a group boundary.
    // Duplicate the last row/column at odd edges without reading padding.
    if(makeFit && pos.x<w && pos.y<h && ((pos.x|pos.y)&1u)==0u){
        uint dx=pos.x+1u<w ? 1u:0u,dy=pos.y+1u<h ? 16u:0u;
        uint4 sum=uint4(tile[tid])+uint4(tile[tid+dx])+uint4(tile[tid+dy])+uint4(tile[tid+dx+dy]);
        fit[(pos.y/2u)*((w+1u)/2u)+pos.x/2u]=uchar4((sum+2u)/4u);
    }
    for(uint i=tid;i<1024;i+=256){
        uint n=atomic_load_explicit(localBins+i,memory_order_relaxed);
        if(n)atomic_fetch_add_explicit(hist+i,n,memory_order_relaxed);
    }
}

// Build a linear plane in display order, without baking in EV or DCP.
kernel void warmScene(constant Frame& f [[buffer(0)]],device const ushort4* plane [[buffer(1)]],
        device half4* target [[buffer(2)]],device const half4* guide [[buffer(8)]],uint2 p [[thread_position_in_grid]]){
    float3 c=scene3(f,plane,int2(p),guide);
    uint2 q=p;
    if(f.flip&1)q.x=f.w-1-q.x;
    if(f.flip&2)q.y=f.h-1-q.y;
    uint index=(f.flip&4)?q.x*f.h+q.y:q.y*f.w+q.x;
    target[index]=half4(half3(c),1.h);
}
kernel void presentScene(constant Frame& f [[buffer(0)]],device const half4* plane [[buffer(1)]],
        device uchar4* target [[buffer(2)]],device atomic_uint* hist [[buffer(3)]],
        device const float* curve [[buffer(4)]],device const ushort* encode [[buffer(5)]],
        device const packed_float3* profile [[buffer(6)]],constant uint2& dimensions [[buffer(7)]],
        device uchar4* fit [[buffer(8)]],constant uint& makeFit [[buffer(9)]],
        uint2 pos [[thread_position_in_grid]],uint tid [[thread_index_in_threadgroup]]){
    threadgroup uchar4 tile[256];
    threadgroup atomic_uint localBins[1024];
    uint w=(f.flip&4)?f.h:f.w,h=(f.flip&4)?f.w:f.h;
    int3 c=0;
    if(pos.x<w && pos.y<h){
        float3 linear=float3(plane[pos.y*w+pos.x].xyz);
        c=int3(renderPixel(f,linear,curve,encode,profile,dimensions,pos).rgb);
    }
    writeTile(tid,pos,w,h,c,tile,localBins,target,hist,fit,makeFit);
}
kernel void finishRAW(constant Frame& f [[buffer(0)]],device const uchar4* plane [[buffer(1)]],
        device uchar4* target [[buffer(2)]],device atomic_uint* hist [[buffer(3)]],
        device uchar4* fit [[buffer(4)]],constant uint& makeFit [[buffer(5)]],
        uint2 pos [[thread_position_in_grid]],uint tid [[thread_index_in_threadgroup]]){
    threadgroup uchar4 tile[256];
    threadgroup atomic_uint localBins[1024];
    uint w=(f.flip&4)?f.h:f.w,h=(f.flip&4)?f.w:f.h;
    int3 c=0;
    if(pos.x<w && pos.y<h){
        uint j=pos.y*w+pos.x;
        c=int3(plane[j].rgb);
        int amt=f.sharp&255,th=f.sharp>>8;
        if(!f.engine3 && (amt || f.nh) && pos.x>0 && pos.y>0 && pos.x+1<w && pos.y+1<h){
            int a=luma(int3(plane[j-1].rgb)),b=luma(int3(plane[j+1].rgb));
            int u=luma(int3(plane[j-w].rgb)),v=luma(int3(plane[j+w].rgb));
            int adjust=textureDelta(luma(c),a,b,u,v,
                luma(int3(plane[j-w-1].rgb)),luma(int3(plane[j-w+1].rgb)),
                luma(int3(plane[j+w-1].rgb)),luma(int3(plane[j+w+1].rgb)),amt,th,f.nh!=0);
            c=clamp(c+adjust,0,255);
        }
    }
    writeTile(tid,pos,w,h,c,tile,localBins,target,hist,fit,makeFit);
}
