#pragma once
#include "CoauthorData.h"
class Scene;
class GameObject;
class SettingBindingService {
public:
  struct Value {
    Coauthor::Json data;
    std::string type, source, error;
    bool overridden = false;
  };
  struct Change {
    std::string id, label;
    Coauthor::Binding target;
    Coauthor::Json before, after;
  };
  struct Plan {
    bool valid = false;
    const Scene *scene = nullptr;
    uint64_t generation = 0;
    std::string identity;
    uint64_t root = 0;
    std::vector<Change> changes;
  };
  static bool Describe(GameObject &, Coauthor::Guide &,
                       std::map<std::string, std::string> &roles,
                       std::string &);
  static GameObject *ResolveRole(GameObject &, const std::string &,
                                 std::string &error);
  static bool Get(GameObject &, const Coauthor::Binding &, Value &,
                  std::string &);
  static bool
  Preview(GameObject &,
          const std::vector<std::pair<Coauthor::GuideField, Coauthor::Json>> &,
          Plan &, std::string &);
  static bool Apply(GameObject &, const Plan &, std::string &);
  static bool Reset(GameObject &, const Coauthor::Binding &, std::string &);
  static bool HasRequirement(GameObject &, const Coauthor::Requirement &,
                             std::string &);
  static bool AddRequirements(GameObject &,
                              const std::vector<Coauthor::Requirement> &,
                              std::string &);
};
