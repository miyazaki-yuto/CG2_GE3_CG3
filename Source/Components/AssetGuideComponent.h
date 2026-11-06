#pragma once
#include "Component.h"
#include <map>
class AssetGuideComponent final : public Component {
public:
  std::string guideGuid;
  std::map<std::string, std::string>
      roles; // role -> prefab object identity, scoped to this hierarchy.
};
