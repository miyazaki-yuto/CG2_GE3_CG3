#pragma once
#include "BehaviorModel.h"
#include <functional>
#include <memory>
class VisualScriptRuntime;
class GameObject;
class InputManager;
struct BehaviorStatus {
    int nodeId = 0;
    uint64_t instanceId = 0;
    float elapsed = 0;
    std::string definitionId, asset, state = "待機中", reason;
    std::vector<std::string> warnings;
};
class BehaviorRunner {
  public:
    explicit BehaviorRunner(VisualScriptRuntime &runtime);
    ~BehaviorRunner();
    const BehaviorDefinition *Definition(const VisualScriptGraph &, const VisualScriptNode &,
                                         GameObject &, std::string &);
    bool Observe(const VisualScriptGraph &document, const VisualScriptNode &call, GameObject &owner,
                 bool condition, const std::map<std::string, Behaviors::Json> &values,
                 std::string &error);
    bool Tick(const VisualScriptGraph &document, GameObject &owner, InputManager *input, float dt,
              std::string &error);
    void CancelAll(bool runGraph = false);
    bool HasActive() const;
    void VisitMutable(const std::function<void(VisualScriptRuntime&)>&);
    void Visit(const std::function<void(const BehaviorDefinition &, int, uint64_t,
                                        const VisualScriptRuntime &)> &visitor) const;
    const std::map<int, BehaviorStatus> &Status() const { return status_; }

  private:
    struct Instance;
    struct Request {
        VisualScriptNode call;
        BehaviorDefinition definition;
        std::map<std::string, Behaviors::Json> values;
        bool pending = false, condition = false, completedLatch = false;
    };
    std::map<int, Request> requests_;
    std::map<int, std::unique_ptr<Instance>> instances_;
    std::map<int, BehaviorStatus> status_;
    VisualScriptRuntime &parent_;
    GameObject *owner_ = nullptr;
    InputManager *input_ = nullptr;
    uint64_t next_ = 1;
    bool ApplyInputs(Instance &, const Request &, GameObject &, bool, std::string &);
    bool TickInstance(Instance &instance, GameObject &owner, InputManager *input, float dt,
                      std::string &error);
    void Abort(Instance &instance, bool runGraph);
};
