#pragma once
#include "Model.h"
namespace AnimationPose {
ModelNode::Quaternion Slerp(ModelNode::Quaternion a, ModelNode::Quaternion b, float weight);
bool Blend(const AnimationLocalPose& a, const AnimationLocalPose& b, float weight,
           AnimationLocalPose& result);
} // namespace AnimationPose
