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
    float uAreaCov;   // area-coverage line edges: 1 on, 0 off
    float uPad;       // room for the pixel filter, canvas units (0 when off)
} pc;

// Area coverage (as vector_draw.cpp fsLine): the edge ramp
// R(x) = clamp(x/aa + 0.5, 0, 1) averaged over a pixel footprint w, from R's
// antiderivative aa * rampInt(x/aa + 0.5).
float rampInt(float t) { float c = clamp(t, 0.0, 1.0); return 0.5*c*c + max(t - 1.0, 0.0); }
float boxRamp(float x, float w, float aa) {
    float h = 0.5*w;
    return aa * (rampInt((x + h)/aa + 0.5) - rampInt((x - h)/aa + 0.5)) / w;
}
