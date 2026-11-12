#pragma once

#include "BlendMode.h"
#include "CommonTypes.h"
#include "GameObject.h"
#include "ParticleDrawer.h"
#include "RendererComponent.h"

#include <memory>
#include <random>
#include <string>
#include <vector>

class AssetManager;
class Graphics;
class LightComponent;
class Material;
class Model;

// 弾が当たった場所で起きる巨大な爆発。
// ・モデル（球・岩）＋専用シェーダー：火球、飛び散る破片、キノコ雲
// ・板ポリのパーティクル：火花、炎、黒煙、砂ぼこり
// ・ExplosionSystem経由の画面効果：衝撃波のゆがみ、激しいフラッシュ、画面の揺れ
// 時間がたつと自分と部品をすべて削除する。
class ExplosionComponent final : public RendererComponent {
public:
    // normalは当たった面の向き。破片と火花はこの向きへ多く飛ぶ。
    ExplosionComponent(Graphics* graphics, const Vector3& normal, float scale = 1.0f);
    ~ExplosionComponent() override;

    void Update(float deltaTime) override;
    void Render() override;
    void OnDestroy() override;

    // 全体の長さ（秒）。この時間がたつと自分を削除する。
    static constexpr float kLifetime = 22.0f;

private:
    struct Particle {
        Vector3 position{};
        Vector3 velocity{};
        float age = 0.0f;
        float lifetime = 1.0f;
        float startSize = 1.0f;
        float endSize = 1.0f;
        float rotation = 0.0f;
        float spin = 0.0f;
        float drag = 0.0f;
        float gravity = 0.0f;   // 正なら落ち、負なら浮かぶ
        Color4 startColor{1, 1, 1, 1};
        Color4 endColor{1, 1, 1, 0};
        bool streak = false;    // 速さに合わせて尾を引く
    };
    struct ParticleGroup {
        std::vector<Particle> particles;
        int texture = -1;
        BlendMode blend = BlendMode::Add;
    };

    enum class PieceKind { Fireball, FireBlob, Debris, CapRing, CapDome, Stem, Skirt };
    struct Piece {
        PieceKind kind = PieceKind::Fireball;
        GameObject::Id object = 0;
        std::shared_ptr<Material> material;
        int index = 0;          // 同じ種類の中での番号
        Vector3 offset{};       // 種類ごとの配置に使う方向
        Vector3 position{};
        Vector3 velocity{};
        Vector3 rotation{};
        Vector3 spin{};
        float size = 1.0f;
        float delay = 0.0f;     // 出現するまでの秒数
        float seed = 0.0f;
        float trailTimer = 0.0f;
        bool settled = false;   // 破片が地面で止まった
    };

    void Begin();
    void SpawnPieces();
    void SpawnInitialParticles();
    GameObject* CreatePiece(Piece& piece, const char* name, const std::shared_ptr<Model>& model,
                            const char* shader, int renderOrder);
    void UpdatePiece(Piece& piece, float deltaTime);
    void UpdateParticles(ParticleGroup& group, float deltaTime);
    void EmitContinuous(float deltaTime);
    void UpdateLight();
    void DestroyEverything();

    // 爆発の中心から見たキノコ雲の頂上の高さと、傘の輪の半径。
    float CloudHeight() const;
    float CapRadius() const;

    float Random(float minimum, float maximum);
    Vector3 RandomDirection();
    Vector3 RandomHemisphere(const Vector3& up, float upwardBias);

    Graphics* graphics_ = nullptr;
    AssetManager* assets_ = nullptr;
    ParticleDrawer* particleDrawer_ = nullptr;
    std::shared_ptr<Model> sphereModel_;
    std::shared_ptr<Model> rockModel_;
    std::string sphereGuid_, rockGuid_, whiteGuid_;
    int whiteTexture_ = -1;

    Vector3 normal_{0, 1, 0};
    Vector3 origin_{};
    // 爆心の真下の地面の高さ。破片・砂ぼこりはここで跳ね返る。
    float groundY_ = 0.0f;
    float scale_ = 1.0f;
    float age_ = 0.0f;
    bool begun_ = false;
    uint64_t blastId_ = 0;
    GameObject::Id lightObject_ = 0;
    LightComponent* light_ = nullptr;

    std::vector<Piece> pieces_;
    ParticleGroup sparks_, fire_, smoke_, dust_, embers_;
    float smokeTimer_ = 0.0f;
    std::vector<ParticleRenderData> renderBuffer_;
    std::mt19937 random_;
};
