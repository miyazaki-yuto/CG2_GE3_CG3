#include "AnimationPose.h"
#include <algorithm>
#include <cmath>
namespace AnimationPose {
ModelNode::Quaternion Slerp(ModelNode::Quaternion a, ModelNode::Quaternion b, float weight) {
    const auto normalize = [](ModelNode::Quaternion q) {
        float length = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
        return length > 1e-8f
                   ? ModelNode::Quaternion{q.x / length, q.y / length, q.z / length, q.w / length}
                   : ModelNode::Quaternion{};
    };
    a = normalize(a);
    b = normalize(b);
    float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (dot < 0) {
        b = {-b.x, -b.y, -b.z, -b.w};
        dot = -dot;
    }
    dot = (std::clamp)(dot, 0.f, 1.f);
    float x = 1 - weight, y = weight;
    if (dot < .9995f) {
        float theta = std::acos(dot), sine = std::sin(theta);
        x = std::sin((1 - weight) * theta) / sine;
        y = std::sin(weight * theta) / sine;
    }
    return normalize({a.x * x + b.x * y, a.y * x + b.y * y, a.z * x + b.z * y, a.w * x + b.w * y});
}
bool Blend(const AnimationLocalPose& a, const AnimationLocalPose& b, float weight,
           AnimationLocalPose& result) {
    if (a.nodes.size() != b.nodes.size() || !std::isfinite(weight))
        return false;
    weight = (std::clamp)(weight, 0.f, 1.f);
    result.nodes.resize(a.nodes.size());
    for (size_t i = 0; i < a.nodes.size(); ++i) {
        const auto left = a.nodes[i], right = b.nodes[i];
        auto& p = result.nodes[i];
        p.translation = left.translation * (1 - weight) + right.translation * weight;
        p.scale = left.scale * (1 - weight) + right.scale * weight;
        p.rotation = Slerp(left.rotation, right.rotation, weight);
        p.useBindMatrix = weight == 0   ? left.useBindMatrix
                          : weight == 1 ? right.useBindMatrix
                                        : left.useBindMatrix && right.useBindMatrix;
    }
    return true;
}
} // namespace AnimationPose
