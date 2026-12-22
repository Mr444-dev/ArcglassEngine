cbuffer Scene : register(b0) {
    row_major float4x4 vp;
    float4 camera;
    float4 base;
    float4 emissionMetal;
    float4 settings;
    float4 offset;
};
struct V { float4 clip:SV_POSITION; float3 world:POSITION; float3 normal:NORMAL; };
V vs(float3 p:POSITION,float3 n:NORMAL,uint id:SV_VertexID) {
    V v;
    p+=offset.xyz;
    v.clip=mul(float4(p,1),vp); v.world=p; v.normal=n;
    if(settings.w>0) {
        float2 uv=float2((id<<1)&2,id&2);
        v.clip=float4(uv*float2(2,-2)+float2(-1,1),.999999,1);
        v.world=float3((uv-.5)*float2(settings.w,1),0);
    }
    return v;
}
float3 brdf(float3 N,float3 V,float3 L,float3 f0,float rough,float metal) {
    float3 H=normalize(V+L);
    float nl=saturate(dot(N,L)), nv=max(.001,saturate(dot(N,V)));
    float nh=saturate(dot(N,H)), vh=saturate(dot(V,H));
    float a2=pow(rough,4);
    float d=a2/(3.141593*pow(nh*nh*(a2-1)+1,2));
    float k=(rough+1)*(rough+1)/8;
    float g=nv*nl/((nv*(1-k)+k)*(nl*(1-k)+k));
    float3 f=f0+(1-f0)*pow(1-vh,5);
    return ((1-f)*(1-metal)*base.rgb/3.141593 + d*g*f/max(4*nv*nl,.0001))*nl;
}
float4 ps(V v):SV_TARGET {
    if(settings.w>0){
        float2 uv=v.world.xy;
        float3 sky=lerp(float3(.028,.046,.09),float3(.19,.28,.36),saturate(.6+uv.y));
        float2 cell=floor(v.clip.xy);
        float star=frac(sin(dot(cell,float2(33.13,71.72)))*7931.2);
        sky+=smoothstep(.998,1,star)*.46;
        float d=length(uv-float2(.53,.86))-.83;
        sky+=exp(-abs(d)*19)*float3(.22,.29,.35);
        if(d<0)sky=lerp(float3(.37,.49,.59),float3(.036,.054,.102),saturate(-d*6));
        sky+=float3(.28,.11,.042)*exp(-6*length(uv-float2(-.49,-.07)));
        return float4(sky,1);
    }
    float3 N=normalize(v.normal), eye=normalize(camera.xyz-v.world);
    if(dot(N,eye)<0) N=-N;
    float metal=saturate(emissionMetal.w), rough=clamp(settings.x,.06,1);
    float3 f0=lerp(.04,base.rgb,metal);
    float3 key=normalize(float3(-.6,.8,.42));
    float3 rim=normalize(float3(.45,.32,-.8));
    float3 r=reflect(-eye,N);
    float3 env=lerp(float3(.055,.042,.065),float3(.45,.65,.95),saturate(r.y*.7+.4));
    env+=float3(1,.64,.34)*pow(saturate(1-abs(r.y-.15)),18)*(1-rough)*2;
    float3 c=brdf(N,eye,key,f0,rough,metal)*float3(4.5,3.8,3.2);
    c+=brdf(N,eye,rim,f0,rough,metal)*float3(1.7,3.4,5.5);
    c+=env*(f0+(1-f0)*pow(1-saturate(dot(N,eye)),5))*(1-.65*rough);
    c+=base.rgb*(1-metal)*(.15+.15*N.y)+emissionMetal.rgb*2;
    c+=settings.y*float3(.06,.68,.54)*pow(1-saturate(dot(N,eye)),3);
    c*=settings.z;
    c=saturate((c*(2.51*c+.03))/(c*(2.43*c+.59)+.14));
    return float4(pow(c,1/2.2),1);
}
