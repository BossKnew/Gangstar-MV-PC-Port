// Interleaved gradient noise gives the same coverage on all submeshes
// of an actor, including depth writes, without sorting transparent draws.
void actorCoverage(float2 pixel, float opacity) {
    if (opacity < 1 && opacity <= frac(52.9829189 * frac(dot(floor(pixel), float2(.06711056, .00583715)))))
        discard;
}
