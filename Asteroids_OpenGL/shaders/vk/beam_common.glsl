// Push constants shared by every beam shader (vector_draw.cpp's uniforms).
layout(push_constant) uniform BeamPC {
    mat4  uProj;
    float uAA;
    float uPremult;
    float uCorePower;
    float uBloomPower;
    float uBloomIntensity;
    float uOverdrive;
    float uFadeInner;
    float uFadeOuter;
} pc;
