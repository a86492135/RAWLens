// RawLens Windows • GPL-3.0-only
// The same row-major operators and colour maths are used in the CPU fallback
// and the NVIDIA kernels. CUDA's global vector_types.h is deliberately not
// part of the interface: building the CPU code never requires a CUDA SDK.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#if defined(__CUDACC__)
#include <cuda_fp16.h>
#define ALDER_PIXEL __host__ __device__ inline
#else
#define ALDER_PIXEL inline
#endif

namespace alder::pixel {
using uint = unsigned;
using ushort = uint16_t;
template<class T> struct V2 {
    T x,y;
    ALDER_PIXEL V2() = default;
    ALDER_PIXEL V2(T a) : x(a),y(a) {}
    ALDER_PIXEL V2(T a,T b) : x(a),y(b) {}
    template<class U> ALDER_PIXEL explicit V2(V2<U> v) : x(T(v.x)), y(T(v.y)) {}
    ALDER_PIXEL T& operator[](int i) { return i==0 ? x:y; }
    ALDER_PIXEL V2 yx() const {return {y,x};}
};
template<class T> struct V3 {
    T x,y,z;
    ALDER_PIXEL V3() = default;
    ALDER_PIXEL V3(T a) : x(a),y(a),z(a) {}
    ALDER_PIXEL V3(T a,T b,T c) : x(a),y(b),z(c) {}
    template<class U> ALDER_PIXEL explicit V3(V3<U> v) : x(T(v.x)), y(T(v.y)), z(T(v.z)) {}
    ALDER_PIXEL T operator[](int i) const { return i==0?x:i==1?y:z; }
    ALDER_PIXEL V2<T> rb() const { return {x,z}; }
};
template<class T> struct V4 {
    T x,y,z,w;
    ALDER_PIXEL V4() = default;
    ALDER_PIXEL V4(T a) : x(a),y(a),z(a),w(a) {}
    ALDER_PIXEL V4(T a,T b,T c,T d) : x(a),y(b),z(c),w(d) {}
    ALDER_PIXEL V4(V3<T> v,T d) : x(v.x),y(v.y),z(v.z),w(d) {}
    ALDER_PIXEL V4(V2<T> a,V2<T> b) : x(a.x),y(a.y),z(b.x),w(b.y) {}
    ALDER_PIXEL V4(V2<T> a,T b,T c) : x(a.x),y(a.y),z(b),w(c) {}
    ALDER_PIXEL T& operator[](int i) { return i==0?x:i==1?y:i==2?z:w; }
    ALDER_PIXEL T operator[](int i) const { return i==0?x:i==1?y:i==2?z:w; }
    ALDER_PIXEL V3<T> xyz() const {return {x,y,z};}
    ALDER_PIXEL V2<T> xy() const {return {x,y};}
    ALDER_PIXEL V2<T> xw() const {return {x,w};}
    ALDER_PIXEL V2<T> yz() const {return {y,z};}
    ALDER_PIXEL V2<T> zw() const {return {z,w};}
    ALDER_PIXEL V2<T> rb() const {return {x,z};}
};
using float2 = V2<float>;
using float3 = V3<float>;
using float4 = V4<float>;
using int2 = V2<int>;
using int3 = V3<int>;
using uint2 = V2<uint>;
using uint3 = V3<uint>;
using uint4 = V4<uint>;
using ushort2 = V2<ushort>;
using uchar3 = V3<uint8_t>;
using uchar4 = V4<uint8_t>;

static_assert(sizeof(uchar4)==4 && sizeof(ushort2)==4 && sizeof(uint)==4);
ALDER_PIXEL int2 operator+(int2 a,int2 b) {return {a.x+b.x,a.y+b.y};}
ALDER_PIXEL int2 operator-(int2 a,int2 b) {return {a.x-b.x,a.y-b.y};}
ALDER_PIXEL int2 operator*(int2 a,int b) {return {a.x*b,a.y*b};}
ALDER_PIXEL int2 operator/(int2 a,int b) {return {a.x/b,a.y/b};}

#define ALDER_BINARY(OP) \
ALDER_PIXEL float2 operator OP(float2 a,float2 b) {return {a.x OP b.x,a.y OP b.y};} \
ALDER_PIXEL float3 operator OP(float3 a,float3 b) {return {a.x OP b.x,a.y OP b.y,a.z OP b.z};} \
ALDER_PIXEL float4 operator OP(float4 a,float4 b) {return {a.x OP b.x,a.y OP b.y,a.z OP b.z,a.w OP b.w};}
ALDER_BINARY(+)
ALDER_BINARY(-)
ALDER_BINARY(*)
ALDER_BINARY(/)
#undef ALDER_BINARY
ALDER_PIXEL float2& operator+=(float2& a,float2 b) {return a=a+b;}
ALDER_PIXEL float2& operator-=(float2& a,float2 b) {return a=a-b;}
ALDER_PIXEL float2& operator*=(float2& a,float b) {return a=a*b;}
ALDER_PIXEL float3& operator+=(float3& a,float3 b) {return a=a+b;}
ALDER_PIXEL float4& operator+=(float4& a,float4 b) {return a=a+b;}
ALDER_PIXEL int min(int a,int b) {return a<b?a:b;}
ALDER_PIXEL int max(int a,int b) {return a>b?a:b;}
ALDER_PIXEL unsigned min(unsigned a,unsigned b) {return a<b?a:b;}
ALDER_PIXEL unsigned max(unsigned a,unsigned b) {return a>b?a:b;}
ALDER_PIXEL float min(float a,float b) {return a<b?a:b;}
ALDER_PIXEL float max(float a,float b) {return a>b?a:b;}
ALDER_PIXEL float abs(float a) {return ::fabsf(a);}
ALDER_PIXEL float round(float a) {return ::roundf(a);}
ALDER_PIXEL float sqrt(float a) {return ::sqrtf(a);}
ALDER_PIXEL float sign(float v) {return float((0.f<v)-(v<0.f));}
ALDER_PIXEL float saturate(float v) {return min(1.f,max(v,0.f));}
ALDER_PIXEL float mix(float a,float b,float t) {return a+(b-a)*t;}
ALDER_PIXEL int clamp(int x,int lo,int hi) {return max(lo,min(hi,x));}
ALDER_PIXEL float clamp(float x,float lo,float hi) {return max(lo,min(hi,x));}
ALDER_PIXEL float smoothstep(float a,float b,float c) {
    float t=saturate((c-a)/(b-a));
    return t*t*(3.f-2.f*t);
}
ALDER_PIXEL float dot(float2 a,float2 b) {return a.x*b.x+a.y*b.y;}
ALDER_PIXEL float dot(float3 a,float3 b) {return a.x*b.x+a.y*b.y+a.z*b.z;}
ALDER_PIXEL float dot(float4 a,float4 b) {return a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w;}
ALDER_PIXEL float length(float3 a) {return sqrt(dot(a,a));}
ALDER_PIXEL float2 min(float2 a,float2 b) {return {min(a.x,b.x),min(a.y,b.y)};}
ALDER_PIXEL float2 max(float2 a,float2 b) {return {max(a.x,b.x),max(a.y,b.y)};}
ALDER_PIXEL float3 max(float3 a,float3 b) {return {max(a.x,b.x),max(a.y,b.y),max(a.z,b.z)};}
ALDER_PIXEL float4 min(float4 a,float4 b) {return {min(a.x,b.x),min(a.y,b.y),min(a.z,b.z),min(a.w,b.w)};}
ALDER_PIXEL float4 max(float4 a,float4 b) {return {max(a.x,b.x),max(a.y,b.y),max(a.z,b.z),max(a.w,b.w)};}
ALDER_PIXEL float2 abs(float2 a) {return {abs(a.x),abs(a.y)};}
ALDER_PIXEL float3 abs(float3 a) {return {abs(a.x),abs(a.y),abs(a.z)};}
ALDER_PIXEL float2 sign(float2 a) {return {sign(a.x),sign(a.y)};}
ALDER_PIXEL float2 saturate(float2 a) {return {saturate(a.x),saturate(a.y)};}
ALDER_PIXEL float3 saturate(float3 a) {return {saturate(a.x),saturate(a.y),saturate(a.z)};}
ALDER_PIXEL float2 round(float2 a) {return {round(a.x),round(a.y)};}
ALDER_PIXEL float3 round(float3 a) {return {round(a.x),round(a.y),round(a.z)};}
ALDER_PIXEL float3 floor(float3 a) {return {::floorf(a.x),::floorf(a.y),::floorf(a.z)};}
ALDER_PIXEL float2 clamp(float2 a,float lo,float hi) {return max(float2(lo),min(float2(hi),a));}
ALDER_PIXEL float3 clamp(float3 a,float lo,float hi) {
    return {clamp(a.x,lo,hi),clamp(a.y,lo,hi),clamp(a.z,lo,hi)};
}
ALDER_PIXEL float3 mix(float3 a,float3 b,float t) {return a+(b-a)*t;}
ALDER_PIXEL float2 smoothstep(float2 a,float2 b,float2 c) {
    return {smoothstep(a.x,b.x,c.x),smoothstep(a.y,b.y,c.y)};
}
ALDER_PIXEL float3 smoothstep(float3 a,float3 b,float3 c) {
    return {smoothstep(a.x,b.x,c.x),smoothstep(a.y,b.y,c.y),smoothstep(a.z,b.z,c.z)};
}

// Scene and guide storage match the 8-byte signed binary16 cells used by
// the Metal engine. No CPU F16C requirement. Inputs are finite and bounded.
ALDER_PIXEL ushort pack(float x) {
#if defined(__CUDA_ARCH__)
    return __half_as_ushort(__float2half_rn(x));
#elif defined(__ARM_FP16_FORMAT_IEEE) && defined(__clang__)
    __fp16 p=static_cast<__fp16>(x);
    ushort bits;
    std::memcpy(&bits,&p,sizeof(bits));
    return bits;
#else
    uint bits;
    std::memcpy(&bits,&x,sizeof(bits));
    uint signBit=(bits>>16)&0x8000u;
    bits &= 0x7fffffffu;
    if(bits<0x38800000u){
        // Scaling by a power of two is exact in this range.
        float y=abs(x)*16777216.f;
        uint q=uint(y);
        float frac=y-float(q);
        return ushort(signBit | (q+(frac>.5f || (frac==.5f && (q&1u)))));
    }
    return ushort(signBit|((bits-0x38000000u+0xfffu+((bits>>13)&1u))>>13));
#endif
}
ALDER_PIXEL float unpack(ushort x) {
#if defined(__CUDA_ARCH__)
    return __half2float(__ushort_as_half(x));
#elif defined(__ARM_FP16_FORMAT_IEEE) && defined(__clang__)
    __fp16 p;
    std::memcpy(&p,&x,sizeof(p));
    return float(p);
#else
    if((x&0x7c00u)==0) return float(x&1023u)*((x&0x8000u)?-1.f:1.f)/16777216.f;
    uint value=(uint(x&0x8000u)<<16)|((uint(x&0x7fffu)+0x1c000u)<<13);
    float result;
    std::memcpy(&result,&value,sizeof(result));
    return result;
#endif
}
struct alignas(8) Cell {
    ushort a,b,c,d;
    ALDER_PIXEL Cell() = default;
    ALDER_PIXEL explicit Cell(float3 rgb):a(pack(rgb.x)),b(pack(rgb.y)),c(pack(rgb.z)),d(0){}
    ALDER_PIXEL explicit Cell(float4 v):a(pack(v.x)),b(pack(v.y)),c(pack(v.z)),d(pack(v.w)){}
    ALDER_PIXEL float3 rgb()const{return {unpack(a),unpack(b),unpack(c)};}
    ALDER_PIXEL float4 values()const{return {unpack(a),unpack(b),unpack(c),unpack(d)};}
};
static_assert(sizeof(Cell)==8);
} // namespace alder::pixel
