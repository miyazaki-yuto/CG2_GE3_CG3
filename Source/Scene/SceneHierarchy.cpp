#include "Scene.h"
#include <algorithm>

std::vector<GameObject*> Scene::HierarchyBackToFront() const {
    std::vector<GameObject*> stack, result;
    stack.reserve(gameObjects_.size());
    result.reserve(gameObjects_.size());
    for (const auto& object : gameObjects_)
        if (!object->GetParent())
            stack.push_back(object.get());
    while (!stack.empty()) {
        auto* object = stack.back();
        stack.pop_back();
        result.push_back(object);
        // Parent background first, then lower siblings, then the visually top sibling.
        for (auto* child : object->GetChildren())
            if (child)
                stack.push_back(child);
    }
    return result;
}
bool Scene::CanMoveInHierarchy(const GameObject& source, const GameObject* target,
                               HierarchyPlacement placement, std::string& error) const {
    if (placement < HierarchyPlacement::Before || placement > HierarchyPlacement::LastRoot) {
        error = "移動方法が無効です。";
        return false;
    }
    if (IsRuntimeUpdateEnabled() || HasPendingDebugFrame()) {
        error = "再生・ノード停止中は並べ替えできません。";
        return false;
    }
    if (source.GetScene() != this || source.IsPendingDestroy() ||
        (target &&
         (target->GetScene() != this || target->IsPendingDestroy() || target == &source))) {
        error = "移動元・移動先が無効です。";
        return false;
    }
    if (placement != HierarchyPlacement::LastRoot && !target) {
        error = "移動先が必要です。";
        return false;
    }
    const auto* parent = placement == HierarchyPlacement::LastRoot    ? nullptr
                         : placement == HierarchyPlacement::LastChild ? target
                                                                      : target->GetParent();
    for (auto* ancestor = parent; ancestor; ancestor = ancestor->GetParent())
        if (ancestor == &source) {
            error = "自分の子の中へ移動できません。";
            return false;
        }
    error.clear();
    return true;
}
bool Scene::MoveInHierarchy(GameObject& source, GameObject* target, HierarchyPlacement placement,
                            std::string& error) {
    if (!CanMoveInHierarchy(source, target, placement, error))
        return false;
    auto* parent = placement == HierarchyPlacement::LastRoot    ? nullptr
                   : placement == HierarchyPlacement::LastChild ? target
                                                                : target->GetParent();
    if (!source.SetParent(parent, true)) {
        error = "親を変更できません。";
        return false;
    }
    if (placement == HierarchyPlacement::LastRoot || placement == HierarchyPlacement::LastChild)
        source.SetSiblingIndex(gameObjects_.size());
    else {
        size_t index = target->GetSiblingIndex() + (placement == HierarchyPlacement::After ? 1 : 0);
        if (source.GetSiblingIndex() < index)
            --index;
        source.SetSiblingIndex(index);
    }
    error.clear();
    return true;
}
