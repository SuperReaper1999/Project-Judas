#include "WaterShaders.h"
namespace JudasRender::WaterShaders {
const char* const SurfaceVertex=R"GLSL(#version 330 core
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec2 coordinate;
layout(location=5) in vec4 referenceData;
uniform mat4 vp;
uniform mat3 basis;
uniform vec3 origin;
uniform ivec3 cells;
uniform float spacing,seconds;
uniform sampler2D field;
uniform int styleRow,motionRow,crestRow;
uniform bool stackedMotion;
uniform float motionAlpha;
out vec2 drift;
out vec4 localStyle;
out vec3 world,baseNormal;
out vec2 uv;
out float activity,column,crest;
flat out int closingFace;
vec4 intervalAt(ivec3 p){int i=(p.z*cells.y+p.y)*cells.x+p.x;return texelFetch(field,ivec2(i%1024,i/1024),0);}
vec4 weights(float t){float a=1.-t;return vec4(a*a*a,3.*t*t*t-6.*t*t+4.,-3.*t*t*t+3.*t*t+3.*t+1.,t*t*t)/6.;}
vec4 second(float t){return vec4(1.-t,3.*t-2.,1.-3.*t,t);}
vec4 derivatives(float t){return vec4(-.5*(1.-t)*(1.-t),1.5*t*t-2.*t,-1.5*t*t+t+.5,.5*t*t);}
void main(){
    uv=coordinate;float referenceHeight=referenceData.w;
    closingFace=referenceData.z>.5?1:0;
    vec2 p=uv/spacing-.5;ivec2 first=ivec2(floor(p));vec2 phase=fract(p);
    vec4 wx=weights(phase.x),wz=weights(phase.y),dx=derivatives(phase.x),dz=derivatives(phase.y);
    vec4 xx=second(phase.x),zz=second(phase.y);
    float curve=0.,weightCurve=0.,trail=0.;
    float referenceBottom=referenceData.y;
    localStyle=vec4(0);drift=vec2(0);
    float sum=0.,bottom=0.,total=0.;vec2 gradient=vec2(0),weightGradient=vec2(0);float speed=0.;
    for(int b=0;b<4;++b)for(int a=0;a<4;++a){
        ivec2 q=clamp(first+ivec2(a-1,b-1),ivec2(0),cells.xz-1);
        vec4 interval=vec4(0);float distance=1.e30;int layer=0;
        for(int yy=0;yy<cells.y;){
            vec4 candidate=intervalAt(ivec3(q.x,yy,q.y));
            if(candidate.z<=0.){yy=max(yy+1,int(candidate.w));continue;}
            if(referenceBottom<=-2.){
                if(candidate.z==-referenceBottom){interval=candidate;layer=yy;break;}
            }else if(candidate.x>referenceHeight)break;
            else if(candidate.y>referenceBottom&&abs(candidate.y-referenceHeight)<distance){interval=candidate;layer=yy;distance=abs(candidate.y-referenceHeight);}
            yy=max(yy+1,int(ceil(candidate.y/spacing-.0001)));
        }
        if(interval.z<=0.)continue;
        float w=wx[a]*wz[b];vec2 d=vec2(dx[a]*wz[b],wx[a]*dz[b]);
        if(motionRow>0){
            int j=2*((stackedMotion?(q.y*cells.y+layer):q.y)*cells.x+q.x);
            ivec2 firstSample=ivec2(j%1024,motionRow+j/1024);
            vec4 animated=mix(texelFetch(field,firstSample,0),
                              texelFetch(field,firstSample+ivec2(1,0),0),motionAlpha);
            interval.y=animated.x;
            interval.w=animated.y;
            drift+=w*animated.zw;
            if(crestRow>0){
                int col=q.y*cells.x+q.x;
                vec4 caps=texelFetch(field,ivec2((col/2)%1024,crestRow+(col/2)/1024),0);
                vec2 pair=(col%2==0)?caps.xy:caps.zw;
                trail+=w*mix(pair.x,pair.y,motionAlpha);
            }
        }
        sum+=w*interval.y;total+=w;gradient+=d*interval.y;weightGradient+=d;speed+=w*interval.w;
        float curvature=xx[a]*wz[b]+wx[a]*zz[b];
        curve+=curvature*interval.y;weightCurve+=curvature;
        bottom+=w*interval.x;
        if(styleRow>0){
            int i=q.y*cells.x+q.x;
            localStyle+=w*texelFetch(field,ivec2(i%1024,styleRow+i/1024),0);
        }
    }
    float height=referenceHeight;
    baseNormal=normal;
    if(total>.000001){height=mix(bottom/total,sum/total,referenceData.x);gradient=(gradient*total-sum*weightGradient)/(total*total*spacing);if(referenceData.z<.5)baseNormal=normalize(basis*vec3(-gradient.x,1,-gradient.y));}
    drift/=max(total,.000001);
    activity=clamp(speed/max(total,.000001),0.,2.);
    column=max(0.,(sum-bottom)/max(total,.000001));
    // Negative Laplacian of the normalized cubic height, in inverse metres.
    // Include weight derivatives at the wet/dry edge. A missing sample is
    // not a zero-height neighbour. Do not whiten the bottom of a trough.
    crest=0.;
    if(total>.000001 && closingFace==0)
        crest=clamp((sum/total*weightCurve+2.*spacing*dot(gradient,weightGradient)-curve)/
                    (total*spacing*spacing),0.,2.);
    // Blend the persistent cap into the same continuous spline as the
    // water. Keep a little instantaneous curvature for a breaking front.
    crest=smoothstep(.14,1.35,crest);
    if(crestRow>0 && total>.000001 && closingFace==0){
        // The spline spreads a narrow white line over several samples.
        // Retain contrast at the front without clipping the quieter tail.
        float coverage=clamp(trail/total,0.,1.);
        crest=mix(crest,coverage*(1.55-.55*coverage),.85);
    }
    localStyle=styleRow>0 && total>.000001 ? localStyle/total : vec4(-1);
    float t=seconds;
    float wave=.008*sin(dot(uv,vec2(1.7,1.1))-t*1.5)+.005*sin(dot(uv,vec2(-2.3,2.8))+t*1.8);
    wave*=smoothstep(0.,.2,height-bottom/max(total,.000001));
    world=origin+basis*vec3(uv.x,height+wave*referenceData.x,uv.y);
    gl_Position=vp*vec4(world,1);
}
)GLSL";
const char* const SurfaceFragment=R"GLSL(#version 330 core
in vec3 world,baseNormal;
in vec4 localStyle;
in vec2 uv,drift;
in float activity,column,crest;
flat in int closingFace;
out vec4 result;
uniform sampler2D sceneColour,sceneDepth;
uniform int reflectionSteps;
uniform mat4 vp,inverseVP,view;
uniform mat3 basis;
uniform vec3 eye,sun,sunColour,waterColour;
uniform vec3 skyColour,ambientColour;
uniform sampler2D environmentMap;
uniform mat3 environmentInverse;
uniform bool hasEnvironment;
uniform float environmentIntensity;
uniform vec2 resolution,viewportOrigin,captureScale;
uniform float seconds,opacity;
uniform bool linearOutput;
vec3 decode(vec3 c){return mix(c/12.92,pow((c+.055)/1.055,vec3(2.4)),step(vec3(.04045),c));}
vec3 encode(vec3 c){return mix(c*12.92,1.055*pow(max(c,vec3(0)),vec3(1./2.4))-.055,step(vec3(.0031308),c));}
vec3 image(vec2 p){vec3 c=texture(sceneColour,p*captureScale).rgb;return linearOutput?c:decode(c);}
vec3 unproject(vec2 p,float depth){vec4 q=inverseVP*vec4(p*2.-1.,depth*2.-1.,1);return q.xyz/q.w;}
float foamHash(vec2 p){
    vec3 k=fract(p.xyx*vec3(.147,.113,.173));
    k+=dot(k,k.zyx+21.71);
    return fract((k.y+k.x)*k.z);
}
float foamNoise(vec2 p){
    vec2 a=floor(p),t=fract(p);
    t=t*t*(3.-2.*t);
    return mix(mix(foamHash(a),foamHash(a+vec2(1,0)),t.x),
               mix(foamHash(a+vec2(0,1)),foamHash(a+vec2(1)),t.x),t.y);
}
vec2 foamDetail(vec2 q,float detail,float grain){
    float large=foamNoise(q);
    vec2 warped=mat2(1.9,1.4,-1.4,1.9)*q+vec2(large,-large)*1.8;
    float medium=foamNoise(warped);
    float bubbles=abs(foamNoise(warped*2.72+medium*1.35)*2.-1.);
    return vec2(mix(.48,.6*large+.4*medium,detail),
                mix(.53,1.-smoothstep(.1,.55,bubbles),grain));
}
vec3 sky(vec3 direction){
    if(hasEnvironment){vec3 d=environmentInverse*direction;vec2 p=vec2(atan(d.z,d.x)/6.2831853,acos(clamp(d.y,-1.,1.))/3.14159265);return textureLod(environmentMap,p,.5).rgb*environmentIntensity;}
    float h=clamp(dot(direction,basis[1])*.5+.5,0.,1.);
    vec3 colour=decode(skyColour)*mix(.7,1.1,pow(h,.7));
    return colour+sunColour*pow(max(dot(direction,sun),0.),350.)*2.;
}
void main(){
    vec2 screen=(gl_FragCoord.xy-viewportOrigin)/resolution;
    bool upperSurface=closingFace==0&&gl_FrontFacing;
    bool traceCrossing=closingFace!=0||upperSurface;
    float lastDistance=0.,lastGap=0.,lastOpaque=1.;
    float wetEdge=1.;
    if(closingFace!=0||upperSurface){
        float opaqueDepth=texture(sceneDepth,screen*captureScale).r;
        lastOpaque=opaqueDepth;
        lastGap=max(0.,2.*(opaqueDepth-gl_FragCoord.z)/gl_FragCoord.w);
        if(opaqueDepth<.99999){
            vec3 opaque=unproject(screen,opaqueDepth);
            // A pool wall may coincide with the finite-domain closing face.
            // Its existing opaque depth owns that interface. Reject the hidden
            // liquid face instead of depth-biasing either surface or reflecting
            // the wall back onto itself through near-identical depth samples.
            float separation=dot(opaque-world,normalize(world-eye));
            if(closingFace!=0&&separation<=max(.002,length(world-eye)*.00001))discard;
            if(upperSurface) {
                // Fade the optical response at the actual opaque intersection.
                // Use the unrefracted ray: an offset lookup could sample a dry
                // bank or borrow a deeper neighbour at a film's edge.
                float across=max(.12,abs(dot(baseNormal,normalize(world-eye))));
                wetEdge=smoothstep(0.,.035,separation*across);
            }
        }
    }
    // Continuous analytic detail, independently sampled per fragment. Geometry
    // subdivision is therefore not the resolution of the specular highlights.
    // Instantaneous flow modulates detail strength, never accumulated phase.
    // Multiplying changing speed by absolute time would flicker in long runs.
    vec2 p=uv;
    const vec4 ripples=vec4(.055,.035,.018,.008);
    vec2 slope=vec2(0);
    slope+=ripples.x*cos(dot(p,vec2(3.7,2.4))-seconds*1.8)*vec2(.84,.54);
    slope+=ripples.y*cos(dot(p,vec2(-6.1,8.4))+seconds*2.3)*vec2(-.59,.81);
    slope+=ripples.z*cos(dot(p,vec2(14.7,9.2))-seconds*3.1)*vec2(.85,.53);
    slope+=ripples.w*cos(dot(p,vec2(-28.1,32.8))+seconds*4.3)*vec2(-.65,.76);
    float footprint=max(fwidth(uv.x),fwidth(uv.y));
    float detail=1.-smoothstep(.017,.077,footprint);
    float grain=1.-smoothstep(.005,.023,footprint);
    float rippleScale=.65+min(activity,1.)*.85;
    slope*=rippleScale;
    vec3 n=normalize(baseNormal-basis[0]*slope.x-basis[2]*slope.y);
    bool below=!gl_FrontFacing;
    if(below)n=-n;
    vec3 v=normalize(eye-world);
    float nv=clamp(dot(n,v),0.,1.);
    float fresnel=.0204+.9796*pow(1.-nv,5.);
    if(below&&1.333*1.333*(1.-nv*nv)>1.)fresnel=1.;
    vec3 screenNormal=mat3(view)*n;
    vec2 refracted=clamp(screen+screenNormal.xy*(.009*wetEdge),vec2(.002),vec2(.998));
    float surfaceDepth=gl_FragCoord.z;
    // Foreground geometry must never be pulled through the water silhouette.
    if(texture(sceneDepth,refracted*captureScale).r<surfaceDepth-.00001)refracted=screen;
    float depth=texture(sceneDepth,refracted*captureScale).r;
    vec3 behind=unproject(refracted,depth);
    float thickness=clamp(length(behind-world),0.,25.);
    vec4 material=localStyle.a<0.?vec4(waterColour,opacity):localStyle;
    // Near-surface agitation makes the bed less legible. Apply to the
    // transmitted ray only. A film at the shoreline still tapers to clear.
    float agitation=smoothstep(.05,.95,activity);
    vec3 absorption=(vec3(.49,.15,.085)+agitation*vec3(.9,.56,.4))*(material.a*1.2);
    vec3 transmission=exp(-absorption*thickness);
    float lightLevel=clamp(dot(ambientColour,vec3(.2126,.7152,.0722))*1.7+dot(sunColour,vec3(.2126,.7152,.0722))*.25,.02,2.);
    vec3 scatter=(mix(vec3(.012,.12,.145),decode(material.rgb),.35)
                 +agitation*vec3(.025,.11,.135))*lightLevel;
    vec3 transmitted=image(refracted);
    if(!below)transmitted=transmitted*transmission+scatter*(1.-transmission);
    vec3 reflectionDirection=reflect(-v,n),reflection=sky(reflectionDirection);
    // Bounded screen-space reflection; offscreen rays use the sky fallback.
    // Start beyond the local surface to avoid reflecting the same depth texel.
    for(int i=0;i<reflectionSteps;++i){
        float distance=.28+float(i*i)*.11;
        vec3 samplePosition=world+reflectionDirection*distance;
        vec4 clip=vp*vec4(samplePosition,1);
        if(clip.w<=0.)break;
        vec2 q=clip.xy/clip.w*.5+.5;
        if(any(lessThan(q,vec2(.005)))||any(greaterThan(q,vec2(.995))))break;
        float d=texture(sceneDepth,q*captureScale).r;
        if(traceCrossing){
            // A nearby depth sample is not a reflection. Require the ray to
            // cross the opaque surface, then interpolate the homogeneous gap
            // so a bank doesn't blink in and out between growing steps.
            // Spend one of the remaining probes validating the intersection.
            float gap=(2.*d-1.)*clip.w-clip.z;
            // A long step can clear a bank and land on the sky. Bracket
            // against the last opaque depth, then spend a remaining probe
            // checking the actual crossing. Never use that depth as a hit.
            if(upperSurface && d>.99999 && lastOpaque<.99999 && i+1<reflectionSteps)
                gap=(2.*lastOpaque-1.)*clip.w-clip.z;
            if(gap>0.){lastDistance=distance;lastGap=gap;lastOpaque=d;continue;}
            if(i+1<reflectionSteps){
                distance=mix(lastDistance,distance,lastGap/max(lastGap-gap,.0000001));
                samplePosition=world+reflectionDirection*distance;
                clip=vp*vec4(samplePosition,1);
                q=clip.xy/clip.w*.5+.5;
                d=texture(sceneDepth,q*captureScale).r;
                ++i;
            }
        }
        if(d>.99999){lastOpaque=d;continue;}
        vec3 hit=unproject(q,d);
        float along=dot(hit-world,reflectionDirection);
        float miss=length((hit-world)-reflectionDirection*along);
        if(along>0.&&miss<.12+distance*.035&&length(hit-samplePosition)<.45){
            float edge=smoothstep(0.,.08,min(min(q.x,q.y),min(1.-q.x,1.-q.y)));
            if(upperSurface){
                // Ripple normals at grazing incidence can send the trace back
                // into the water. The submerged bed belongs to transmission
                // only. Near the waterline the reflected ripple cone straddles
                // air and water. Fade uncertain hits into the environment over
                // twice the maximum combined slope (reflection doubles tilt).
                float above=dot(hit-world,basis[1]);
                float spread=2.*dot(ripples,vec4(1))*rippleScale;
                edge*=smoothstep(0.,.03+spread*along,above);
                edge*=1.-smoothstep(0.,.45,length(hit-samplePosition));
                edge*=1.-smoothstep(.55,1.,miss/(.12+distance*.035));
                // A rough crest sees a cone, not a pin-sharp bank against
                // the sky. Spend only leftover probes on silhouette coverage.
                // Find how far the opaque bank extends above this hit.
                float rough=smoothstep(.03,.28,activity);
                if(rough>.01 && edge>.001 && i+1<reflectionSteps){
                    vec4 up=vp*vec4(basis[1]*(.32*spread*along*rough),0.);
                    vec4 centre=vp*vec4(hit,1.);
                    float covered=0.,skyline=1.,test=1.;
                    for(int tap=1;tap<=4 && i+tap<reflectionSteps;++tap){
                        vec4 sampleClip=centre+up*test;
                        if(sampleClip.w<=0.)break;
                        vec2 pos=sampleClip.xy/sampleClip.w*.5+.5;
                        if(any(lessThan(pos,vec2(0)))||any(greaterThan(pos,vec2(1))))break;
                        if(texture(sceneDepth,pos*captureScale).r>.99999)skyline=test;
                        else {covered=test;if(test==1.)break;}
                        test=(covered+skyline)*.5;
                    }
                    edge*=mix(1.,smoothstep(0.,1.,covered),rough);
                }
            }
            reflection=mix(reflection,image(q),edge);break;
        }
        if(traceCrossing)break;
    }
    if(below)reflection=mix(reflection,scatter,.65);
    vec3 halfVector=normalize(v+sun);
    float highlight=pow(max(dot(n,halfVector),0.),320.)*.85;
    vec3 colour=mix(transmitted,reflection,fresnel)+sunColour*highlight;
    // Shear in the swash zone and bending at a moving crest. Never use
    // screen depth for the envelope: a quiet pool wall or the dry side of
    // a boat can be close to the surface without generating white water.
    if(upperSurface && activity>.12){
        float shallows=1.-smoothstep(.07,.63,column);
        float wash=shallows*smoothstep(.12,.67,activity);
        float cap=crest*smoothstep(.32,1.15,activity);
        float churn=wash+(1.-wash)*cap*.58;
        if(churn>.001){
            // Break the front into curved ribbons and fine bubbles.
            // Advancing depth and motion move the envelope; the small scales
            // dissolve with distance instead of shimmering under the camera.
            // Alternate two short-lived material patches carried by the
            // upper current. Reset each only at zero weight. A changing
            // direction can never multiply an entire session's elapsed time.
            float cycle=fract(seconds*1.5625)-.5;
            float offset=fract(cycle+1.)-.5;
            vec2 q=uv*5.7+slope*.6;
            vec2 travel=drift*(.64*5.7);
            vec2 foam=mix(foamDetail(q-travel*cycle,detail,grain),
                          foamDetail(q-travel*offset,detail,grain),
                          smoothstep(0.,.5,abs(cycle)));
            float lace=foam.x,bubbles=foam.y;
            float fringe=smoothstep(.17,.85,lace+.32*churn-.12);
            float cover=churn*(.1+fringe*(.41+.56*bubbles));
            vec3 white=mix(vec3(.27,.59,.64),vec3(.84,.94,.965),fringe)*lightLevel;
            colour=mix(colour,white,clamp(cover,0.,.93));
        }
    }
    if(wetEdge<1.)colour=mix(image(screen),colour,wetEdge);
    colour=clamp(colour,vec3(0),vec3(60000));
    result=vec4(linearOutput?colour:encode(colour),1);
}
)GLSL";
const char* const FullscreenVertex=R"GLSL(#version 330 core
out vec2 uv;
void main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);uv=p;gl_Position=vec4(p*2.-1.,0,1);}
)GLSL";
const char* const UnderwaterFragment=R"GLSL(#version 330 core
in vec2 uv;out vec4 result;
uniform sampler2D sceneDepth,sceneColour;
uniform bool linearOutput;
uniform sampler2D field;
uniform mat4 inverseVP;
uniform mat3 inverseBasis;
uniform vec3 origin,extent;
uniform vec3 ambientColour,sunColour,waterColour;
uniform float opacity;
uniform ivec3 cells;
uniform float spacing,seconds;
uniform int columnRow,styleRow;
uniform bool hasPadding;
uniform vec2 captureScale;
vec3 local(vec3 p){return inverseBasis*(p-origin);}
vec3 unproject(float depth){vec4 p=inverseVP*vec4(uv*2.-1.,depth*2.-1.,1);return p.xyz/p.w;}
vec4 intervalAt(ivec3 p){int i=(p.z*cells.y+p.y)*cells.x+p.x;return texelFetch(field,ivec2(i%1024,i/1024),0);}
vec4 columnAt(int i){return texelFetch(field,ivec2(i%1024,columnRow+i/1024),0);}
float mediumDepth(vec3 p,out vec4 material){
    material=vec4(0);
    if(any(lessThan(p,vec3(0)))||p.x>=extent.x||p.z>=extent.z||p.y>=extent.y+.02)return -1.;
    vec2 coordinate=p.xz/spacing-.5;
    ivec2 first=ivec2(floor(coordinate));vec2 f=fract(coordinate);
    int y=int(floor(p.y/spacing));float lower=0.,upper=0.,weight=0.;
    // A single wet run per column with one tint is the ordinary tank case.
    // Fetch the four taps together and test the same Y limits in parallel.
    if(columnRow>=0 && styleRow==0){
        ivec2 lo=max(first,ivec2(0)),hi=min(first+1,cells.xz-1);
        vec4 a=columnAt(lo.y*cells.x+lo.x),b=columnAt(lo.y*cells.x+hi.x);
        vec4 c=columnAt(hi.y*cells.x+lo.x),d=columnAt(hi.y*cells.x+hi.x);
        if(hasPadding && (f.y<.5?(f.x<.5?a.w:b.w):(f.x<.5?c.w:d.w)) < -1.)return -1.;
        vec4 bottom=vec4(a.x,b.x,c.x,d.x),top=vec4(a.y,b.y,c.y,d.y);
        vec4 w=vec4(1.-f.x,f.x,1.-f.x,f.x)*vec4(1.-f.y,1.-f.y,f.y,f.y);
        w*=step(vec4(a.z,b.z,c.z,d.z),vec4(y))*step(vec4(y),vec4(a.w,b.w,c.w,d.w));
        w*=step(bottom-.01,vec4(p.y))*step(vec4(p.y),top+.08);
        lower=dot(w,bottom);upper=dot(w,top);weight=dot(w,vec4(1));
    }else{
        if(hasPadding&&intervalAt(ivec3(int(p.x/spacing),0,int(p.z/spacing))).z<0.)return -1.;
        for(int z=0;z<2;++z)for(int x=0;x<2;++x){
            ivec2 q=clamp(first+ivec2(x,z),ivec2(0),cells.xz-1);
            vec4 interval=vec4(0);
            if(columnRow>=0){
                int i=q.y*cells.x+q.x;
                interval=columnAt(i);
                if(float(y)<interval.z||float(y)>interval.w||p.y<interval.x-.01||p.y>interval.y+.08)continue;
            }else{
                for(int dy=-1;dy<=1;++dy){int yy=y+dy;if(yy<0||yy>=cells.y)continue;
                    vec4 candidate=intervalAt(ivec3(q.x,yy,q.y));
                    if(candidate.z>0.&&p.y>=candidate.x-.01&&p.y<=candidate.y+.08){interval=candidate;break;}}
                if(interval.z<=0.)continue;
            }
            float w=(x==0?1.-f.x:f.x)*(z==0?1.-f.y:f.y);
            lower+=w*interval.x;upper+=w*interval.y;weight+=w;
            if(styleRow>0){
                int i=q.y*cells.x+q.x;
                vec4 s=texelFetch(field,ivec2(i%1024,styleRow+i/1024),0);
                material+=vec4(s.rgb,1.)*(w*s.a);
            }
        }
        if(styleRow>0)material/=max(weight,.000001);
    }
    float wave=.008*sin(dot(p.xz,vec2(1.7,1.1))-seconds*1.5)+.005*sin(dot(p.xz,vec2(-2.3,2.8))+seconds*1.8);
    wave*=smoothstep(0.,.2,(upper-lower)/max(weight,.000001));
    return weight>.3?min(p.y-lower/weight,upper/weight+wave-p.y):-1.;
}
bool wet(vec3 p){vec4 unused;return mediumDepth(p,unused)>=0.;}
vec3 decode(vec3 c){return mix(c/12.92,pow((c+.055)/1.055,vec3(2.4)),step(vec3(.04045),c));}
vec3 encode(vec3 c){return mix(c*12.92,1.055*pow(max(c,vec3(0)),vec3(1./2.4))-.055,step(vec3(.0031308),c));}
void main(){
    vec3 background=texture(sceneColour,uv*captureScale).rgb;
    result=vec4(background,1);
    vec3 start=local(unproject(0.)),end=local(unproject(texture(sceneDepth,uv*captureScale).r));
    vec3 ray=end-start;float lengthRay=length(ray);if(lengthRay<.0001){return;}
    float limit=min(lengthRay,35.);vec3 direction=ray/lengthRay;
    // Only the medium adjacent to the near plane needs this post-process.
    // Distant submerged geometry is coloured by the refracting surface pass.
    vec4 previous;
    float immersion=smoothstep(-.012,.012,mediumDepth(start,previous));
    if(immersion<=0.)return;
    // Clip to the region before marching: an upward sky ray should integrate
    // centimetres to the surface, not span the camera's entire far plane.
    for(int axis=0;axis<3;++axis)if(abs(direction[axis])>.000001){
        float exit=((direction[axis]>0.?extent[axis]:0.)-start[axis])/direction[axis];
        limit=min(limit,max(exit,0.));
    }
    float travel=limit;
    // Only differently authored neighbours have a style atlas. Integrate
    // opacity and opacity-weighted colour over the same bounded wet segments.
    vec4 optical=vec4(0);
    for(int i=1;i<=12;++i){float t=limit*float(i)/12.;
        vec4 current;
        if(mediumDepth(start+direction*t,current)<0.){
            float lo=limit*float(i-1)/12.,hi=t;
            for(int j=0;j<8;++j){float mid=(lo+hi)*.5;if(wet(start+direction*mid))lo=mid;else hi=mid;}
            travel=(lo+hi)*.5;
            if(styleRow>0)optical+=previous*(travel-limit*float(i-1)/12.);
            break;
        }
        if(styleRow>0){optical+=(previous+current)*(limit/24.);previous=current;}
    }
    // A subtle moving depth-space caustic cue belongs only to visible submerged
    // geometry. It is visual light redistribution, never a physical force.
    float caustic=0.;
    if(texture(sceneDepth,uv*captureScale).r<.9999){
        vec2 p=end.xz*3.2;
        float a=sin(p.x+sin(p.y*1.31+seconds*.8));
        float b=cos(p.y+sin(p.x*1.1-seconds*.5));
        caustic=pow(max(0.,1.-abs(a+b)*.5),9.)*exp(-travel*.25);
    }
    float depth=styleRow>0?optical.a:travel*opacity;
    vec3 tint=styleRow>0&&depth>.000001?optical.rgb/depth:waterColour;
    vec3 transmission=exp(-vec3(.38,.15,.085)*depth*1.2);
    vec3 source=linearOutput?background:decode(background);
    float lightLevel=clamp(dot(ambientColour,vec3(.2126,.7152,.0722))*1.7+dot(sunColour,vec3(.2126,.7152,.0722))*.25,.02,2.);
    vec3 scatter=mix(vec3(.012,.12,.145),decode(tint),.35)*lightLevel;
    vec3 filtered=source*transmission+scatter*(1.-transmission);
    filtered+=vec3(.014,.025,.022)*caustic;
    vec3 colour=mix(source,filtered,immersion);
    result=vec4(linearOutput?colour:encode(colour),1);
}
)GLSL";
}
