#include "AssetManager.h"
#include "Scene.h"
#include "VisualScriptComponent.h"
#include <algorithm>
bool Scene::EventSchema(const std::string &guid,
                        Coauthor::EventDefinition &result, std::string &error) {
  if (const auto found = typedSchemas_.find(guid);
      found != typedSchemas_.end()) {
    result = found->second;
    return true;
  }
  Coauthor::Json json;
  if (!assetManager_ ||
      !Coauthor::Load(*assetManager_, guid, "Event", json, error) ||
      !Coauthor::Read(json, result, error)) {
    if (error.empty())
      error = "共通イベントがありません。";
    return false;
  }
  typedSchemas_[guid] = result;
  return true;
}
std::shared_ptr<void> Scene::SubscribeTyped(GameObject::Id owner,
                                            const std::string &guid,
                                            TypedCallback callback,
                                            std::string &error) {
  std::erase_if(typedListeners_, [&](const auto &l) {
    return l.lifetime.expired() || !FindGameObject(l.owner);
  });
  Coauthor::EventDefinition schema;
  if (!FindGameObject(owner) || !callback ||
      !EventSchema(guid, schema, error) || typedListeners_.size() >= 128) {
    if (error.empty())
      error = "イベントの購読先または上限を確認してください。";
    return {};
  }
  auto lifetime = std::make_shared<int>(0);
  typedListeners_.push_back({owner, guid, lifetime, std::move(callback)});
  error.clear();
  return lifetime;
}
void Scene::TypedResult(const ScriptEvent &event, const std::string &state,
                        const std::string &reason) {
  auto found =
      std::find_if(typedDeliveries_.begin(), typedDeliveries_.end(),
                   [&](const auto &d) { return d.request == event.request; });
  TypedDelivery value{
      event.request,   event.target,
      event.sender,    gameSession_ ? gameSession_->GetRuntimeFrame() : 0,
      event.eventGuid, state,
      reason};
  if (found == typedDeliveries_.end()) {
    typedDeliveries_.push_back(std::move(value));
    while (typedDeliveries_.size() > 256)
      typedDeliveries_.pop_front();
  } else
    *found = std::move(value);
}
uint64_t Scene::QueueTypedEvent(GameObject::Id target, GameObject::Id sender,
                                const std::string &guid,
                                const Coauthor::Values &values,
                                std::string &error, int originDepth) {
  const auto reject = [&](const std::string &state,
                          const std::string &message) -> uint64_t {
    ScriptEvent failure;
    failure.target = target;
    failure.sender = sender;
    failure.eventGuid = guid;
    failure.request = nextTypedRequest_++;
    TypedResult(failure, state, message);
    error = message;
    return 0;
  };
  auto *object = FindGameObject(target);
  if (!object || object->IsPendingDestroy()) {
    return reject("MissingTarget", "イベントの送信先が削除されています。");
  }
  if (!object->IsActiveInHierarchy()) {
    return reject("Inactive", "イベントの送信先は無効です。");
  }
  if (scriptEvents_.size() >= 128 ||
      (std::max)(typedDispatchDepth_, originDepth) >= 32) {
    return reject("Limit", "イベントの待機数または連鎖上限に達しました。");
  }
  Coauthor::EventDefinition schema;
  Coauthor::Values resolved;
  if (!EventSchema(guid, schema, error) ||
      !Coauthor::ValidatePayload(schema, values, resolved, error))
    return 0;
  bool receiver = false;
  if (auto *script = object->GetComponent<VisualScriptComponent>();
      script && script->IsEnabled())
    for (const auto &node : script->GetGraph().GetNodes())
      receiver = receiver || (node.type == VisualScriptNodeType::EventTyped &&
                              node.eventAsset == guid);
  for (const auto &l : typedListeners_)
    receiver = receiver ||
               (l.owner == target && l.event == guid && !l.lifetime.expired());
  if (!receiver) {
    return reject("NoReceiver",
                  "送信先にこの共通イベントの受信処理がありません。");
  }
  ScriptEvent event;
  event.target = target;
  event.sender = sender;
  event.name = schema.name;
  event.eventGuid = guid;
  event.payload = std::move(resolved);
  event.request = nextTypedRequest_++;
  event.depth = (std::max)(typedDispatchDepth_, originDepth) + 1;
  TypedResult(event, "Queued", {});
  scriptEvents_.push_back(event);
  error.clear();
  return event.request;
}
bool Scene::DispatchTyped(ScriptEvent &event) {
  auto *object = FindGameObject(event.target);
  if (!object || object->IsPendingDestroy()) {
    TypedResult(event, "MissingTarget", "配信前に対象が削除されました。");
    return true;
  }
  if (!object->IsActiveInHierarchy()) {
    TypedResult(event, "Inactive", "配信前に対象が無効化されました。");
    return true;
  }
  auto *script = object->GetComponent<VisualScriptComponent>();
  if (script && script->IsEnabled() && !script->HasStarted())
    return false;
  struct DepthScope {
    int &value;
    int previous;
    ~DepthScope() { value = previous; }
  } depthScope{typedDispatchDepth_, typedDispatchDepth_};
  typedDispatchDepth_ = event.depth;
  bool received = false;
  std::string error;
  if (script && script->IsEnabled())
    for (const auto &node : script->GetGraph().GetNodes())
      if (node.type == VisualScriptNodeType::EventTyped &&
          node.eventAsset == event.eventGuid) {
        received = script->ReceiveTypedEvent(event.eventGuid, event.payload,
                                             FindGameObject(event.sender),
                                             error, event.depth);
        break;
      }
  // Snapshot subscriptions: callbacks may add or release listeners.
  const auto listeners = typedListeners_;
  for (const auto &listener : listeners)
    if (listener.owner == event.target && listener.event == event.eventGuid)
      if (auto lifetime = listener.lifetime.lock())
        try {
          listener.callback(event.payload, event.sender);
          received = true;
        } catch (const std::exception &e) {
          error = e.what();
        }
  TypedResult(event,
              !error.empty() ? "ReceiverError"
              : received     ? "Delivered"
                             : "NoReceiver",
              error.empty()
                  ? (received ? "配信しました。" : "受信処理がありません。")
                  : error);
  return true;
}
