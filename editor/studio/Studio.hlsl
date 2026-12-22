cbuffer Scene : register(b0) {
    row_major float4x4 vp;
    float4 camera;
    float4 base;
    float4 emissionMetal;
    float4 settings;
    float4 offset; float4 ground; uint4 maps,extra; float4 footprints[1];
};

cbuffer Lighting : register(b1) { row_major float4x4 lightVP; float4 emitter;row_major float4x4 nearVP;uint4 levels; };
Texture2D<float> depthMap : register(t1);
float visibility(float3 p){
    if(ground.w<=0)return 1;
    float3 q=mul(float4(p,1),lightVP).xyz;
    float3 nearPos=mul(float4(p,1),nearVP).xyz;
    bool close=all(abs(nearPos.xy)<.99)&&distance(camera.xyz,p)<distance(camera.xyz,emitter.xyz);
    if(close)q=nearPos;
    float2 st=q.xy*float2(.5,-.5)+.5;
    if(any(st<.001)||any(st>.999)||q.z<0||q.z>1)return 1;
    float sum=0;
    [unroll]for(int y=-1;y<=1;y++)[unroll]for(int x=-1;x<=1;x++)
        sum+=q.z-.00012<=depthMap.Load(int3(int2(st*2048)+int2(close?2048:0,0)+int2(x,y),0))?1:0;
    return sum/9;
}
ByteAddressBuffer atlas : register(t0);
float4 readPixel(uint i){ return asfloat(atlas.Load4(16*i)); }
float4 sampleMap(uint start,float2 uv){
    if(!start)return 1;
    uint2 size=(uint2)readPixel(start).xy;
    float2 st=frac(uv)*size;
    uint2 p=min(uint2(st),size-1);
    uint2 q=(p+1)%size;
    uint a=start+1+p.y*size.x,b=start+1+q.y*size.x;
    return lerp(lerp(readPixel(a+p.x),readPixel(a+q.x),frac(st.x)),
                lerp(readPixel(b+p.x),readPixel(b+q.x),frac(st.x)),frac(st.y));
}
float3 panorama(uint index,float3 dir){
    return sampleMap(index,float2(.5+atan2(dir.z,dir.x+1e-7)*.15915494,acos(clamp(dir.y,-1,1))*.31830989)).rgb;
}
ByteAddressBuffer rig:register(t2);
float4 transformJoint(float4 v,uint joint){
    uint address=uint(offset.w)*48+64*joint;
    return v.x*asfloat(rig.Load4(address))+v.y*asfloat(rig.Load4(address+16))+v.z*asfloat(rig.Load4(address+32))+v.w*asfloat(rig.Load4(address+48));
}
struct V { float2 uv:TEXCOORD; float4 clip:SV_POSITION; float3 world:POSITION; float3 normal:NORMAL; };
V vs(float3 p:POSITION,float3 n:NORMAL,float2 tex:TEXCOORD,uint id:SV_VertexID) {
    V v; v.uv=tex*footprints[0].x;
    if(offset.w>0&&settings.w==0){
        uint at=id*48;
        float4 w=asfloat(rig.Load4(at+32));
        if(dot(w,1)>0){
            float4 bind=float4(asfloat(rig.Load3(at)),1);
            uint4 joints=rig.Load4(at+16);float4 skinned=0;
            [unroll]for(int j=0;j<4;j++)skinned+=w[j]*transformJoint(bind,joints[j]);
            p=transformJoint(skinned,extra.z+rig.Load(at+12)).xyz;
        }
    }
    p+=offset.xyz;
    v.clip=mul(float4(p,1),vp); v.world=p; v.normal=n;
    if(settings.w>0) {
        float2 uv=float2((id<<1)&2,id&2);
        v.clip=float4(uv*float2(2,-2)+float2(-1,1),.999999,1);
        v.world=float3((uv-.5)*float2(settings.w,1),0);
    }
    return v;
}
float3 brdf(float3 N,float3 V,float3 L,float3 f0,float rough,float metal,float3 albedo) {
    float3 H=normalize(V+L);
    float nl=saturate(dot(N,L)), nv=max(.001,saturate(dot(N,V)));
    float nh=saturate(dot(N,H)), vh=saturate(dot(V,H));
    float a2=pow(rough,4);
    float d=a2/(3.141593*pow(nh*nh*(a2-1)+1,2));
    float k=(rough+1)*(rough+1)/8;
    float g=nv*nl/((nv*(1-k)+k)*(nl*(1-k)+k));
    float3 f=f0+(1-f0)*pow(1-vh,5);
    return ((1-f)*(1-metal)*albedo/3.141593 + d*g*f/max(4*nv*nl,.0001))*nl;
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
        float3 front=-float3(sin(offset.x)*cos(offset.y),sin(offset.y),cos(offset.x)*cos(offset.y));
        float3 right=normalize(cross(front,float3(0,1,0)));
        float3 ray=normalize(front+.798*(uv.x*right-uv.y*cross(right,front)));
        if(maps.w){
            float3 hdr=panorama(maps.w,ray)*settings.z;
            sky=pow(hdr/(1+hdr),1/2.2);
        }
        if(ground.w>0 && ray.y<-.001){
            float t=(ground.y-camera.y)/ray.y;
            float2 d=(camera.xz+ray.xz*t-ground.xz)/ground.w;
            float3 floorCol=lerp(float3(.14,.17,.22),sky,smoothstep(.72,2,length(d)));
            float shade=0;
            [unroll] for(int i=0;i<1;i++){
                float4 spot=footprints[i];
                float dist=length(camera.xz+ray.xz*t-spot.xy)/max(.0001,spot.z);
                shade=max(shade,spot.w*(1-smoothstep(.55,1.35,dist)));
            }
            if(t>0)sky=floorCol*(1-.46*shade)*lerp(.42,1,visibility(camera.xyz+t*ray));
        }
        if(extra.z){
            float time=extra.w*.001;
            float2 tile=uv*17+float2(-.21,.38)*time;
            float seed=frac(sin(dot(floor(tile),float2(127.1,311.7)))*43758.54);
            float2 local=frac(tile)-.5-.31*sin(seed*54+float2(time*.67,1.9));
            sky+=float3(.97,.71,.43)*exp(-dot(local,local)*1800)*smoothstep(.65,1,seed)*(.45+.35*sin(time+seed*80));
        }
        return float4(sky,1);
    }
    float3 N=normalize(v.normal), eye=normalize(camera.xyz-v.world);
    if(dot(N,eye)<0) N=-N;
    float3 albedo=base.rgb*pow(sampleMap(maps.x,v.uv).rgb,2.2);
    float4 mr=sampleMap(maps.y,v.uv);
    float metal=saturate(emissionMetal.w*mr.b), rough=clamp(settings.x*mr.g,.06,1);
    if(maps.z){
        float3 a=cross(ddy(v.world),N),b=cross(N,ddx(v.world));
        float3 T=a*ddx(v.uv.x)+b*ddy(v.uv.x);
        float3 B=a*ddx(v.uv.y)+b*ddy(v.uv.y);
        float3 bump=sampleMap(maps.z,v.uv).xyz*2-1;
        bump.xy*=footprints[0].y;float scale=rsqrt(max(1e-16,max(dot(T,T),dot(B,B))));
        N=normalize(N*bump.z+(T*bump.x+B*bump.y)*scale);
    }
    float3 f0=lerp(.04,albedo,metal);
    float3 key=normalize(float3(-.6,.8,.42));
    float3 rim=normalize(float3(.45,.32,-.8));
    float3 r=reflect(-eye,N);
    float3 env=lerp(float3(.055,.042,.065),float3(.45,.65,.95),saturate(r.y*.7+.4));
    env+=float3(1,.64,.34)*pow(saturate(1-abs(r.y-.15)),18)*(1-rough)*2;
    if(extra.x>0){
        float lod=rough*3;
        uint a=lod<1?extra.x:lod<2?levels.x:levels.y;
        uint b=lod<1?levels.x:lod<2?levels.y:levels.z;
        env=lerp(panorama(a,r),panorama(b,r),saturate(lod-min(2,floor(lod))));
    }
    float3 c=brdf(N,eye,key,f0,rough,metal,albedo)*float3(4.5,3.8,3.2)*visibility(v.world);
    c+=brdf(N,eye,rim,f0,rough,metal,albedo)*float3(1.7,3.4,5.5);
    c+=env*(f0+(1-f0)*pow(1-saturate(dot(N,eye)),5))*(1-.65*rough);
    if(extra.x)c+=albedo*(1-metal)*panorama(levels.w,N);else c+=albedo*(1-metal)*(.15+.15*N.y);
    c*=sampleMap(maps.w,v.uv).r;
    c+=emissionMetal.rgb*footprints[0].z*pow(sampleMap(extra.y,v.uv).rgb,2.2);
    c+=settings.y*float3(.06,.68,.54)*pow(1-saturate(dot(N,eye)),3);
    c*=settings.z;
    c=saturate((c*(2.51*c+.03))/(c*(2.43*c+.59)+.14));
    return float4(pow(c,1/2.2),1);
}

struct Particle { float3 pos; float age; float3 velocity; float lifetime; };
StructuredBuffer<Particle> swarm:register(t3);
RWStructuredBuffer<Particle> state:register(u0);
cbuffer Step:register(b2){float dt,clock;uint count,previous;float floorY;};
[numthreads(64,1,1)]
void simulate(uint id:SV_DispatchThreadID){
    if(id>=count)return;
    Particle p=state[id];
    if(id>=previous||p.age>=p.lifetime){
        float h=frac(id*.618034+clock*.01),a=id*2.39996+clock*.27;
        float3 axis=float3(cos(a),0,sin(a));
        p.pos=axis*(.72+.21*h)+float3(0,floorY+.2,0);
        p.velocity=float3(-axis.z,.8+h,axis.x)*.55;
        p.age=0;p.lifetime=2.2+h*2;
    }
    p.velocity+=dt*float3(-p.pos.x*.57,-.68,-p.pos.z*.57);
    p.pos+=p.velocity*dt;p.age+=dt;
    if(p.pos.y<floorY){p.pos.y=floorY;p.velocity.y=abs(p.velocity.y)*.65;}
    state[id]=p;
}
struct Spark {float4 clip:SV_POSITION;float3 uv:TEXCOORD;};
Spark sparkVS(uint id:SV_VertexID,uint instance:SV_InstanceID){
    Spark o;
    float2 corner=float2(id==1||id==4||id==5?1:-1,id==2||id==3||id==5?1:-1);
    Particle p=swarm[instance];
    float life=p.age/p.lifetime;
    float3 pos=emitter.xyz+emitter.w*p.pos;
    o.clip=mul(float4(pos,1),vp);
    o.clip.xy+=corner*float2(1/settings.y,1)*emitter.w*.027;
    o.uv=float3(corner,sin(life*3.14159));return o;
}
float4 sparkPS(Spark v):SV_TARGET{
    float d=dot(v.uv.xy,v.uv.xy);
    return float4(float3(1,.57,.24)*v.uv.z*(exp(-d*20)+.2*exp(-d*4)),0);
}
