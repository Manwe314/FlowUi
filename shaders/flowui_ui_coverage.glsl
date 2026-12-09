float flowUiBoxDistance(vec2 point, vec2 halfExtent) {
    vec2 offset = abs(point) - halfExtent;
    return length(max(offset, vec2(0.0))) + min(max(offset.x, offset.y), 0.0);
}

float flowUiRadiiLimit(float extent, float adjacentRadii) {
    return adjacentRadii > 0.0 ? min(1.0, extent / adjacentRadii) : 1.0;
}

float flowUiAdjustCorner(float distance, vec2 fromCorner, float radius) {
    vec2 fromCenter = fromCorner + vec2(radius);
    if (radius > 0.0 && min(fromCenter.x, fromCenter.y) > 0.0)
        return max(distance, length(fromCenter) - radius);
    return distance;
}

float flowUiExplicitRoundedDistance(vec2 point, vec2 halfExtent, vec4 radii) {
    vec2 extent = halfExtent * 2.0;
    float horizontal = min(flowUiRadiiLimit(extent.x, radii.x + radii.y),
                           flowUiRadiiLimit(extent.x, radii.w + radii.z));
    float vertical = min(flowUiRadiiLimit(extent.y, radii.x + radii.w),
                         flowUiRadiiLimit(extent.y, radii.y + radii.z));
    radii *= min(horizontal, vertical);
    float distance = flowUiBoxDistance(point, halfExtent);
    distance = flowUiAdjustCorner(distance, -point - halfExtent, radii.x);
    distance = flowUiAdjustCorner(distance, vec2(point.x, -point.y) - halfExtent, radii.y);
    distance = flowUiAdjustCorner(distance, point - halfExtent, radii.z);
    return flowUiAdjustCorner(distance, vec2(-point.x, point.y) - halfExtent, radii.w);
}
