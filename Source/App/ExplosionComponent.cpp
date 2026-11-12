#include "ExplosionComponent.h"

#include "AssetManager.h"
#include "DebugCamera.h"
#include "ExplosionSystem.h"
#include "Graphics.h"
#include "LightComponent.h"
#include "Material.h"
#include "Model.h"
#include "ModelRendererComponent.h"
#include "Scene.h"
#include "ShaderManager.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace {
constexpr float kPi = std::numbers::pi_v<float>;
const Vector3 kUp{0.0f, 1.0f, 0.0f};

// 0〜1に収める。
float Saturate(float value) {
    return std::clamp(value, 0.0f, 1.0f);
}
float Smoothstep(float edge0, float edge1, float value) {
    const float t = Saturate((value - edge0) / (edge1 - edge0));
    return t * t * (3.0f - 2.0f * t);
}
// 0から1へ素早く近づく。爆発の広がり方に使う。
float Approach(float time, float speed) {
    return 1.0f - std::exp(-(std::max)(time, 0.0f) * speed);
}
float Lerp(float a, float b, float t) {
    return a + (b - a) * t;
}
Color4 Lerp(const Color4& a, const Color4& b, float t) {
    return {Lerp(a.r, b.r, t), Lerp(a.g, b.g, t), Lerp(a.b, b.b, t), Lerp(a.a, b.a, t)};
}
Vector3 Normalized(Vector3 value) {
    if (value.Length() < 1e-5f) {
        return kUp;
    }
    value.Normalize();
    return value;
}

// 部品の数。多いほど派手だが重くなる。
constexpr int kFireBlobCount = 10;
constexpr int kDebrisCount = 30;
constexpr int kCapRingCount = 18;
constexpr int kCapDomeCount = 7;
constexpr int kStemCount = 12;
constexpr int kSkirtCount = 16;
// パーティクルの上限（ParticleDrawerは1回10000枚まで）。
constexpr size_t kMaxSmokeParticles = 900;
constexpr size_t kMaxFireParticles = 900;

const char* const kSpherePath = "Resources/Effects/Explosion/Sphere.obj";
const char* const kRockPath = "Resources/Effects/Explosion/Rock.obj";
const char* const kSparkPath = "Resources/Effects/Explosion/Spark.png";
const char* const kFlamePath = "Resources/Effects/Explosion/Flame.png";
const char* const kSmokePath = "Resources/Effects/Explosion/Smoke.png";
const char* const kWhitePath = "Resources/White.png";
// シェーダーグラフで作った材質（Resources/Shaders/Explosion/*.shadergraph.json）。
// シェーダーグラフ画面で開いてノードを編集し、「保存して適用」すると爆発の見た目が変わる。
const char* const kFireShader = "ExplosionFire";
const char* const kSmokeShader = "ExplosionSmoke";
const char* const kDebrisShader = "ExplosionDebris";

std::string FindGuid(AssetManager& assets, const char* path, bool model) {
    std::string guid = assets.FindGuidByPath(path);
    if (guid.empty()) {
        guid = model ? assets.ImportModel(path) : assets.ImportTexture(path);
    }
    return guid;
}
} // namespace

ExplosionComponent::ExplosionComponent(Graphics* graphics, const Vector3& normal, float scale)
    : graphics_(graphics), normal_(Normalized(normal)), scale_(scale),
      random_(std::random_device{}()) {
    // 火花・炎は半透明の部品より後に描く。
    SetRenderOrder(kTransparentRenderOrder + 30);
}

ExplosionComponent::~ExplosionComponent() {
    if (blastId_ != 0) {
        ExplosionSystem::Remove(blastId_);
    }
}

float ExplosionComponent::Random(float minimum, float maximum) {
    return std::uniform_real_distribution<float>(minimum, maximum)(random_);
}

Vector3 ExplosionComponent::RandomDirection() {
    const float z = Random(-1.0f, 1.0f);
    const float angle = Random(0.0f, 2.0f * kPi);
    const float r = std::sqrt((std::max)(0.0f, 1.0f - z * z));
    return {r * std::cos(angle), z, r * std::sin(angle)};
}

// upの側へ寄った向き。upwardBiasが大きいほど真上に集まる。
Vector3 ExplosionComponent::RandomHemisphere(const Vector3& up, float upwardBias) {
    Vector3 direction = RandomDirection();
    if (Vector3::Dot(direction, up) < 0.0f) {
        direction = direction * -1.0f;
    }
    return Normalized(direction + up * upwardBias);
}

float ExplosionComponent::CloudHeight() const {
    return scale_ * 34.0f * Approach(age_ - 0.4f, 1.0f / 3.2f);
}

float ExplosionComponent::CapRadius() const {
    return scale_ * (3.0f + 9.0f * Approach(age_ - 0.4f, 1.0f / 3.5f));
}

void ExplosionComponent::Begin() {
    begun_ = true;
    GameObject* owner = GetOwner();
    Scene* scene = owner->GetScene();
    origin_ = owner->GetTransform().GetWorldPosition();
    groundY_ = origin_.y;
    // 壁や物に当たっても、キノコ雲と砂ぼこりは真下の地面から立てる。
    Scene::RaycastHit ground;
    if (scene->Raycast(origin_ + kUp * 0.5f, {0.0f, -1.0f, 0.0f}, 200.0f, ground)) {
        groundY_ = ground.point.y;
    }

    assets_ = scene->GetAssetManager();
    particleDrawer_ = graphics_ != nullptr ? graphics_->GetParticleDrawer() : nullptr;
    if (assets_ != nullptr) {
        sphereGuid_ = FindGuid(*assets_, kSpherePath, true);
        rockGuid_ = FindGuid(*assets_, kRockPath, true);
        whiteGuid_ = FindGuid(*assets_, kWhitePath, false);
        sphereModel_ = assets_->LoadModel(sphereGuid_);
        rockModel_ = assets_->LoadModel(rockGuid_);
        whiteTexture_ = assets_->LoadTexture(whiteGuid_);
        sparks_.texture = assets_->LoadTexture(FindGuid(*assets_, kSparkPath, false));
        embers_.texture = sparks_.texture;
        fire_.texture = assets_->LoadTexture(FindGuid(*assets_, kFlamePath, false));
        smoke_.texture = assets_->LoadTexture(FindGuid(*assets_, kSmokePath, false));
        dust_.texture = smoke_.texture;
    }
    sparks_.blend = embers_.blend = fire_.blend = BlendMode::Add;
    smoke_.blend = dust_.blend = BlendMode::Normal;

    blastId_ = ExplosionSystem::Add(origin_, scale_);

    // 一瞬だけ周りを真っ白に照らし、その後は火球の橙色の光が残る。
    if (graphics_ != nullptr && graphics_->GetLightingManager() != nullptr) {
        GameObject& lightObject = scene->CreateGameObject("Explosion Light");
        lightObject.GetTransform().SetPosition(origin_ + normal_ * (2.0f * scale_));
        light_ = lightObject.AddComponent<LightComponent>(graphics_->GetLightingManager(),
                                                          LightComponent::LightType::Point);
        light_->GetColor() = {1.0f, 0.62f, 0.3f, 1.0f};
        light_->SetRadius(45.0f * scale_);
        lightObject_ = lightObject.GetId();
    }

    SpawnPieces();
    SpawnInitialParticles();
}

GameObject* ExplosionComponent::CreatePiece(Piece& piece, const char* name,
                                            const std::shared_ptr<Model>& model, const char* shader,
                                            int renderOrder) {
    if (model == nullptr || whiteTexture_ < 0) {
        return nullptr;
    }
    Scene* scene = GetOwner()->GetScene();
    GameObject& object = scene->CreateGameObject(name);
    auto* renderer = object.AddComponent<ModelRendererComponent>(
        model, whiteTexture_, model == rockModel_ ? rockGuid_ : sphereGuid_, whiteGuid_);
    renderer->SetRenderOrder(renderOrder);
    // 頂点を押し出すので、元の球の大きさで画面外と判定させない。
    renderer->SetFrustumCullingEnabled(false);
    ShaderManager* shaders = scene->GetShaderManager();
    if (shaders != nullptr && shaders->GetMaterialPipelineState(shader) != nullptr) {
        piece.material = std::make_shared<Material>(shaders, shader);
        piece.material->SetFloat("Seed", piece.seed);
        renderer->SetShaderMaterial(0, piece.material);
    }
    // 出番が来るまでは見えない大きさにしておく。
    object.GetTransform().SetScale({0.0001f, 0.0001f, 0.0001f});
    object.GetTransform().SetPosition(origin_);
    piece.object = object.GetId();
    return &object;
}

void ExplosionComponent::SpawnPieces() {
    const auto add = [&](PieceKind kind, int index, const char* name, const std::shared_ptr<Model>& model,
                         const char* shader, int order) -> Piece& {
        Piece piece;
        piece.kind = kind;
        piece.index = index;
        piece.seed = Random(0.0f, 50.0f);
        piece.size = Random(0.85f, 1.15f);
        piece.position = origin_;
        pieces_.push_back(piece);
        CreatePiece(pieces_.back(), name, model, shader, order);
        return pieces_.back();
    };
    const int smokeOrder = kTransparentRenderOrder + 10;
    const int fireOrder = kTransparentRenderOrder + 20;

    // 中心の火球。後でキノコ雲の傘の中へ昇っていく。
    Piece& core = add(PieceKind::Fireball, 0, "Explosion Fireball", sphereModel_, kFireShader, fireOrder);
    if (core.material) {
        core.material->SetFloat4("Tint", 1.0f, 0.92f, 0.82f, 1.0f);
        core.material->SetFloat("Displace", 0.35f);
    }
    // 周りに噴き出す小さな火の玉。
    for (int i = 0; i < kFireBlobCount; ++i) {
        Piece& blob = add(PieceKind::FireBlob, i, "Explosion Fire", sphereModel_, kFireShader, fireOrder);
        blob.offset = RandomHemisphere(normal_, 0.4f);
        blob.delay = Random(0.0f, 0.15f);
        blob.size = Random(0.5f, 1.0f);
        if (blob.material) {
            blob.material->SetFloat4("Tint", 1.0f, 0.8f, 0.6f, 1.0f);
            blob.material->SetFloat("Displace", 0.45f);
        }
    }
    // 飛び散る破片。
    for (int i = 0; i < kDebrisCount; ++i) {
        Piece& rock = add(PieceKind::Debris, i, "Explosion Debris", rockModel_, kDebrisShader, kOpaqueRenderOrder);
        rock.velocity = RandomHemisphere(normal_, 0.6f) * (scale_ * Random(12.0f, 38.0f));
        rock.spin = {Random(-12.0f, 12.0f), Random(-12.0f, 12.0f), Random(-12.0f, 12.0f)};
        rock.rotation = {Random(0.0f, 6.28f), Random(0.0f, 6.28f), Random(0.0f, 6.28f)};
        rock.size = scale_ * Random(0.15f, 0.65f);
        rock.position = origin_ + normal_ * (0.5f * scale_);
        if (rock.material) {
            rock.material->SetFloat4("Tint", 0.32f, 0.29f, 0.27f, 1.0f);
        }
    }
    // キノコ雲：傘のドーナツ、てっぺん、柱、根元に広がる砂ぼこり。
    const auto smokeTint = [](Piece& piece, float r, float g, float b) {
        if (piece.material) {
            piece.material->SetFloat4("Tint", r, g, b, 1.0f);
            piece.material->SetFloat("Displace", 0.7f);
        }
    };
    for (int i = 0; i < kCapRingCount; ++i) {
        Piece& puff = add(PieceKind::CapRing, i, "Mushroom Cloud Cap", sphereModel_, kSmokeShader, smokeOrder);
        puff.delay = 0.9f + Random(0.0f, 0.3f);
        smokeTint(puff, 0.4f, 0.34f, 0.3f);
    }
    for (int i = 0; i < kCapDomeCount; ++i) {
        Piece& puff = add(PieceKind::CapDome, i, "Mushroom Cloud Top", sphereModel_, kSmokeShader, smokeOrder);
        puff.delay = 0.8f + Random(0.0f, 0.2f);
        smokeTint(puff, 0.44f, 0.38f, 0.34f);
    }
    for (int i = 0; i < kStemCount; ++i) {
        Piece& puff = add(PieceKind::Stem, i, "Mushroom Cloud Stem", sphereModel_, kSmokeShader, smokeOrder);
        puff.delay = 0.8f + i * 0.08f;
        smokeTint(puff, 0.36f, 0.31f, 0.28f);
    }
    for (int i = 0; i < kSkirtCount; ++i) {
        Piece& puff = add(PieceKind::Skirt, i, "Explosion Dust Ring", sphereModel_, kSmokeShader, smokeOrder);
        puff.delay = 0.1f + Random(0.0f, 0.15f);
        smokeTint(puff, 0.58f, 0.5f, 0.41f);
    }
}

void ExplosionComponent::SpawnInitialParticles() {
    const float s = scale_;
    // 目がくらむ閃光。一瞬だけ巨大な光の玉を出す。
    {
        Particle flash;
        flash.position = origin_ + normal_ * (1.5f * s);
        flash.lifetime = 0.35f;
        flash.startSize = 26.0f * s;
        flash.endSize = 40.0f * s;
        flash.startColor = {1.0f, 1.0f, 0.95f, 1.0f};
        flash.endColor = {1.0f, 0.6f, 0.2f, 0.0f};
        fire_.particles.push_back(flash);
    }
    // 火花：とても速く、尾を引いて飛ぶ。
    for (int i = 0; i < 450; ++i) {
        Particle p;
        p.position = origin_ + normal_ * (0.3f * s);
        p.velocity = RandomHemisphere(normal_, 0.25f) * (s * Random(15.0f, 65.0f));
        p.lifetime = Random(0.6f, 2.2f);
        p.startSize = p.endSize = s * Random(0.1f, 0.28f);
        p.gravity = 9.8f;
        p.drag = 1.1f;
        p.startColor = {1.0f, 0.95f, 0.75f, 1.0f};
        p.endColor = {1.0f, 0.35f, 0.05f, 0.0f};
        p.streak = true;
        sparks_.particles.push_back(p);
    }
    // 燃えかす：ゆっくり舞って長く光る。
    for (int i = 0; i < 160; ++i) {
        Particle p;
        p.position = origin_ + RandomDirection() * (s * Random(0.0f, 2.0f));
        p.velocity = RandomHemisphere(kUp, 0.5f) * (s * Random(4.0f, 16.0f));
        p.lifetime = Random(2.5f, 6.0f);
        p.startSize = p.endSize = s * Random(0.08f, 0.18f);
        p.gravity = 2.0f;
        p.drag = 0.6f;
        p.startColor = {1.0f, 0.6f, 0.15f, 1.0f};
        p.endColor = {0.8f, 0.15f, 0.02f, 0.0f};
        embers_.particles.push_back(p);
    }
    // 炎：火球の表面から外へ噴き出し、昇りながら赤黒く消える。
    for (int i = 0; i < 260; ++i) {
        Particle p;
        const Vector3 direction = RandomHemisphere(normal_, 0.2f);
        p.position = origin_ + direction * (s * Random(0.0f, 2.0f));
        p.velocity = direction * (s * Random(4.0f, 18.0f)) + kUp * (3.0f * s);
        p.lifetime = Random(0.5f, 1.6f);
        p.startSize = s * Random(1.5f, 3.0f);
        p.endSize = s * Random(4.0f, 8.0f);
        p.gravity = -3.0f;
        p.drag = 2.0f;
        p.rotation = Random(0.0f, 6.28f);
        p.spin = Random(-2.0f, 2.0f);
        p.startColor = {1.0f, 0.72f, 0.32f, 0.85f};
        p.endColor = {0.6f, 0.08f, 0.02f, 0.0f};
        fire_.particles.push_back(p);
    }
    // 砂ぼこり：地面すれすれを輪になって広がる。
    for (int i = 0; i < 140; ++i) {
        Particle p;
        const float angle = Random(0.0f, 2.0f * kPi);
        const Vector3 direction{std::cos(angle), 0.0f, std::sin(angle)};
        p.position = Vector3{origin_.x, groundY_ + 0.3f * s, origin_.z} + direction * s;
        p.velocity = direction * (s * Random(12.0f, 34.0f)) + kUp * (s * Random(0.5f, 3.0f));
        p.lifetime = Random(2.5f, 5.0f);
        p.startSize = s * 1.5f;
        p.endSize = s * Random(5.0f, 9.0f);
        p.gravity = 1.0f;
        p.drag = 1.4f;
        p.rotation = Random(0.0f, 6.28f);
        p.spin = Random(-0.5f, 0.5f);
        p.startColor = {0.55f, 0.47f, 0.38f, 0.75f};
        p.endColor = {0.45f, 0.4f, 0.35f, 0.0f};
        dust_.particles.push_back(p);
    }
}

void ExplosionComponent::EmitContinuous(float deltaTime) {
    const float s = scale_;
    smokeTimer_ += deltaTime;
    constexpr float kInterval = 1.0f / 60.0f;
    while (smokeTimer_ >= kInterval) {
        smokeTimer_ -= kInterval;
        // 根元から湧き上がる黒煙。
        if (age_ > 0.2f && age_ < 7.0f && smoke_.particles.size() < kMaxSmokeParticles) {
            Particle p;
            const float angle = Random(0.0f, 2.0f * kPi);
            const float radius = s * Random(0.0f, 3.0f);
            p.position = Vector3{origin_.x + std::cos(angle) * radius, groundY_ + s * 0.5f,
                                 origin_.z + std::sin(angle) * radius};
            p.velocity = kUp * (s * Random(2.0f, 6.0f)) +
                         Vector3{std::cos(angle), 0.0f, std::sin(angle)} * (s * Random(0.0f, 2.0f));
            p.lifetime = Random(4.0f, 8.0f);
            p.startSize = s * 2.0f;
            p.endSize = s * Random(6.0f, 11.0f);
            p.gravity = -1.5f;
            p.drag = 0.4f;
            p.rotation = Random(0.0f, 6.28f);
            p.spin = Random(-0.3f, 0.3f);
            p.startColor = {0.18f, 0.16f, 0.15f, 0.8f};
            p.endColor = {0.32f, 0.3f, 0.29f, 0.0f};
            smoke_.particles.push_back(p);
        }
        // 柱に沿って昇る煙。キノコ雲の柱を太く見せる。
        if (age_ > 1.0f && age_ < 12.0f && smoke_.particles.size() < kMaxSmokeParticles &&
            Random(0.0f, 1.0f) < 0.45f) {
            Particle p;
            const float height = CloudHeight() * Random(0.05f, 0.85f);
            p.position = Vector3{origin_.x + Random(-1.5f, 1.5f) * s, origin_.y + height,
                                 origin_.z + Random(-1.5f, 1.5f) * s};
            p.velocity = kUp * (s * Random(1.0f, 3.0f));
            p.lifetime = Random(3.0f, 6.0f);
            p.startSize = s * 3.0f;
            p.endSize = s * Random(6.0f, 9.0f);
            p.gravity = -0.5f;
            p.drag = 0.3f;
            p.rotation = Random(0.0f, 6.28f);
            p.spin = Random(-0.3f, 0.3f);
            p.startColor = {0.36f, 0.33f, 0.31f, 0.55f};
            p.endColor = {0.42f, 0.4f, 0.38f, 0.0f};
            smoke_.particles.push_back(p);
        }
        // 傘の下側で燃え続ける炎。
        if (age_ > 0.6f && age_ < 6.0f && fire_.particles.size() < kMaxFireParticles &&
            Random(0.0f, 1.0f) < 0.6f) {
            Particle p;
            const float angle = Random(0.0f, 2.0f * kPi);
            const float radius = CapRadius() * Random(0.2f, 0.9f);
            p.position = Vector3{origin_.x + std::cos(angle) * radius, origin_.y + CloudHeight() * 0.92f,
                                 origin_.z + std::sin(angle) * radius};
            p.velocity = kUp * (s * Random(0.5f, 2.0f));
            p.lifetime = Random(0.6f, 1.2f);
            p.startSize = s * Random(2.0f, 3.5f);
            p.endSize = s * Random(4.0f, 6.0f);
            p.rotation = Random(0.0f, 6.28f);
            p.spin = Random(-1.0f, 1.0f);
            const float heat = Saturate(1.0f - age_ / 6.0f);
            p.startColor = {1.0f, 0.55f + 0.3f * heat, 0.2f, 0.7f * heat};
            p.endColor = {0.5f, 0.06f, 0.01f, 0.0f};
            fire_.particles.push_back(p);
        }
    }
}

void ExplosionComponent::UpdateParticles(ParticleGroup& group, float deltaTime) {
    auto& particles = group.particles;
    for (size_t i = 0; i < particles.size();) {
        Particle& p = particles[i];
        p.age += deltaTime;
        if (p.age >= p.lifetime) {
            p = particles.back();
            particles.pop_back();
            continue;
        }
        p.velocity = p.velocity * (std::max)(0.0f, 1.0f - p.drag * deltaTime);
        p.velocity.y -= p.gravity * deltaTime;
        p.position = p.position + p.velocity * deltaTime;
        // 地面より下へは潜らせない。
        if (p.position.y < groundY_ + 0.05f && p.velocity.y < 0.0f) {
            p.position.y = groundY_ + 0.05f;
            p.velocity.y *= -0.3f;
            p.velocity.x *= 0.6f;
            p.velocity.z *= 0.6f;
        }
        p.rotation += p.spin * deltaTime;
        ++i;
    }
}

void ExplosionComponent::UpdatePiece(Piece& piece, float deltaTime) {
    Scene* scene = GetOwner()->GetScene();
    GameObject* object = scene->FindGameObject(piece.object);
    if (object == nullptr) {
        return;
    }
    const float s = scale_;
    const float t = age_ - piece.delay;
    // 全体は最後にゆっくり薄れて消える。
    const float masterFade = 1.0f - Smoothstep(14.0f, kLifetime - 1.0f, age_);
    Vector3 scale{0.0001f, 0.0001f, 0.0001f};
    float heat = 0.0f, opacity = 0.0f;

    const Vector3 capCenter = origin_ + kUp * CloudHeight();
    const float capRadius = CapRadius();

    if (t >= 0.0f) {
        switch (piece.kind) {
        case PieceKind::Fireball: {
            float radius = s * (1.5f + 5.5f * Approach(t, 7.0f)) + s * 0.6f * (std::max)(0.0f, t - 1.0f);
            radius = (std::min)(radius, s * 9.0f);
            // 火球は昇りながらキノコ雲の傘の中心へ入っていく。
            piece.position = origin_ + normal_ * (radius * 0.35f) +
                             kUp * (std::max)(0.0f, CloudHeight() * 0.85f - radius * 0.35f);
            scale = {radius, radius, radius};
            heat = (std::max)(0.15f, std::pow(Saturate(1.0f - t / 5.0f), 1.3f));
            opacity = (1.0f - Smoothstep(3.0f, 8.0f, t)) * masterFade;
            break;
        }
        case PieceKind::FireBlob: {
            const float lifetime = 1.4f + piece.size;
            const float radius = s * piece.size * (1.0f + 2.5f * Approach(t, 5.0f));
            piece.position = origin_ + piece.offset * (s * (2.0f + 7.0f * Approach(t, 3.0f))) + kUp * (t * 2.0f * s);
            scale = {radius, radius, radius};
            heat = Saturate(1.0f - t / lifetime);
            opacity = t < lifetime ? 1.0f - Smoothstep(0.3f * lifetime, lifetime, t) : 0.0f;
            if (opacity <= 0.0f) {
                scale = {0.0001f, 0.0001f, 0.0001f};
            }
            break;
        }
        case PieceKind::Debris: {
            if (!piece.settled) {
                piece.velocity.y -= 18.0f * deltaTime;
                piece.position = piece.position + piece.velocity * deltaTime;
                piece.rotation = piece.rotation + piece.spin * deltaTime;
                const float bottom = groundY_ + piece.size * 0.4f;
                if (piece.position.y < bottom && piece.velocity.y < 0.0f) {
                    piece.position.y = bottom;
                    piece.velocity = Vector3{piece.velocity.x * 0.55f, -piece.velocity.y * 0.35f,
                                             piece.velocity.z * 0.55f};
                    piece.spin = piece.spin * 0.5f;
                    if (piece.velocity.Length() < 1.5f) {
                        piece.settled = true;
                    }
                }
            }
            heat = Saturate(1.0f - t / (3.0f + piece.seed * 0.04f));
            // 冷えて落ち着いた破片は、最後に地面へ沈んで消える。
            const float sink = Smoothstep(9.0f, 12.0f, t);
            const float size = piece.size * (1.0f - sink);
            scale = {size, size, size};
            opacity = 1.0f;
            // 熱いうちは炎と煙の尾を引く。
            piece.trailTimer += deltaTime;
            if (!piece.settled && heat > 0.05f && piece.trailTimer > 0.035f) {
                piece.trailTimer = 0.0f;
                if (fire_.particles.size() < kMaxFireParticles && heat > 0.3f) {
                    Particle p;
                    p.position = piece.position;
                    p.lifetime = Random(0.25f, 0.5f);
                    p.startSize = piece.size * 2.2f;
                    p.endSize = piece.size * 3.5f;
                    p.rotation = Random(0.0f, 6.28f);
                    p.startColor = {1.0f, 0.7f, 0.3f, heat};
                    p.endColor = {0.6f, 0.1f, 0.02f, 0.0f};
                    fire_.particles.push_back(p);
                }
                if (smoke_.particles.size() < kMaxSmokeParticles) {
                    Particle p;
                    p.position = piece.position;
                    p.velocity = kUp * (0.8f * s);
                    p.lifetime = Random(1.2f, 2.2f);
                    p.startSize = piece.size * 1.5f;
                    p.endSize = piece.size * 5.0f + s;
                    p.rotation = Random(0.0f, 6.28f);
                    p.spin = Random(-0.6f, 0.6f);
                    p.startColor = {0.15f, 0.13f, 0.12f, 0.6f};
                    p.endColor = {0.3f, 0.28f, 0.27f, 0.0f};
                    smoke_.particles.push_back(p);
                }
            }
            break;
        }
        case PieceKind::CapRing: {
            // 傘の縁は、外側を上へ・内側を下へ転がるドーナツ状の渦になる。
            const float angle = piece.index * (2.0f * kPi / kCapRingCount) + age_ * 0.05f;
            const Vector3 radial{std::cos(angle), 0.0f, std::sin(angle)};
            const float roll = age_ * 1.1f + piece.index * 0.7f;
            const float minor = capRadius * 0.45f;
            piece.position = capCenter + radial * (capRadius + minor * std::cos(roll)) +
                             kUp * (minor * 0.8f * std::sin(roll));
            const float radius = capRadius * 0.55f * piece.size * Smoothstep(0.0f, 1.2f, t);
            scale = {radius, radius * 0.8f, radius};
            piece.rotation = {0.0f, angle, roll};
            heat = Saturate(1.2f - age_ / 6.0f);
            opacity = Smoothstep(0.0f, 0.8f, t) * masterFade;
            break;
        }
        case PieceKind::CapDome: {
            if (piece.index == 0) {
                piece.position = capCenter + kUp * (capRadius * 0.5f);
            } else {
                const float angle = piece.index * (2.0f * kPi / (kCapDomeCount - 1)) + age_ * 0.08f;
                piece.position = capCenter + Vector3{std::cos(angle), 0.0f, std::sin(angle)} * (capRadius * 0.55f) +
                                 kUp * (capRadius * 0.25f);
            }
            const float radius = capRadius * (piece.index == 0 ? 0.9f : 0.75f) * piece.size * Smoothstep(0.0f, 1.2f, t);
            scale = {radius, radius * 0.85f, radius};
            piece.rotation = {0.0f, age_ * 0.1f + piece.seed, 0.0f};
            heat = Saturate(1.1f - age_ / 6.0f);
            opacity = Smoothstep(0.0f, 0.8f, t) * masterFade;
            break;
        }
        case PieceKind::Stem: {
            const float fraction = (piece.index + 0.5f) / kStemCount;
            const float width = s * (1.4f + 1.2f * (1.0f - fraction)) + capRadius * 0.12f;
            const float wobble = std::sin(age_ * 0.7f + piece.index) * width * 0.25f;
            piece.position = origin_ + kUp * (fraction * CloudHeight() * 0.92f) +
                             Vector3{wobble, 0.0f, std::cos(age_ * 0.6f + piece.index * 1.7f) * width * 0.2f};
            const float radius = width * piece.size * Smoothstep(0.0f, 0.6f, t);
            scale = {radius, radius * 1.3f, radius};
            piece.rotation = {0.0f, age_ * 0.2f + piece.seed, 0.0f};
            heat = Saturate(1.0f - age_ / 5.0f) * (1.0f - fraction * 0.6f);
            opacity = Smoothstep(0.0f, 0.6f, t) * masterFade;
            break;
        }
        case PieceKind::Skirt: {
            const float angle = piece.index * (2.0f * kPi / kSkirtCount) + piece.seed;
            const float ring = s * (2.0f + 26.0f * Approach(t, 1.0f / 2.2f));
            piece.position = Vector3{origin_.x + std::cos(angle) * ring,
                                     groundY_ + s * 1.2f * (1.0f + 0.3f * std::sin(piece.seed)),
                                     origin_.z + std::sin(angle) * ring};
            const float radius = s * (1.6f + 2.5f * Approach(t, 0.5f)) * piece.size;
            scale = {radius * 1.3f, radius * 0.7f, radius * 1.3f};
            piece.rotation = {0.0f, angle, 0.0f};
            heat = Saturate(0.6f - t / 2.0f);
            opacity = Approach(t, 4.0f) * (1.0f - Smoothstep(4.0f, 11.0f, t)) * masterFade;
            break;
        }
        }
    }

    TransformData& transform = object->GetTransform().GetLocalTransform();
    transform.translate = piece.position;
    transform.rotate = piece.rotation;
    transform.scale = scale;
    if (piece.material) {
        piece.material->SetFloat("Heat", heat);
        piece.material->SetFloat("Opacity", opacity);
        piece.material->SetFloat("Age", (std::max)(t, 0.0f));
    }
}

void ExplosionComponent::UpdateLight() {
    if (light_ == nullptr) {
        return;
    }
    Scene* scene = GetOwner()->GetScene();
    GameObject* lightObject = scene->FindGameObject(lightObject_);
    if (lightObject == nullptr) {
        light_ = nullptr;
        return;
    }
    // 最初の閃光はとても強く、その後は昇る火球の光が残る。
    const float flash = 25.0f * std::exp(-age_ * 10.0f);
    const float glow = 3.0f * Saturate(1.0f - age_ / 6.0f);
    light_->SetIntensity((flash + glow) * scale_);
    lightObject->GetTransform().SetPosition(origin_ + normal_ * (2.0f * scale_) + kUp * (CloudHeight() * 0.7f));
}

void ExplosionComponent::Update(float deltaTime) {
    if (!begun_) {
        Begin();
    }
    age_ += deltaTime;
    if (blastId_ != 0) {
        if (age_ > ExplosionSystem::kShockwaveSeconds + 0.5f) {
            ExplosionSystem::Remove(blastId_);
            blastId_ = 0;
        } else {
            ExplosionSystem::Update(blastId_, origin_, age_);
        }
    }
    for (Piece& piece : pieces_) {
        UpdatePiece(piece, deltaTime);
    }
    EmitContinuous(deltaTime);
    for (ParticleGroup* group : {&sparks_, &embers_, &fire_, &smoke_, &dust_}) {
        UpdateParticles(*group, deltaTime);
    }
    UpdateLight();
    if (age_ >= kLifetime) {
        DestroyEverything();
        GetOwner()->GetScene()->DestroyGameObject(*GetOwner());
    }
}

void ExplosionComponent::Render() {
    if (particleDrawer_ == nullptr) {
        return;
    }
    // カメラの目の前にある板ポリは薄くして、画面全体が煙で覆われないようにする。
    const DebugCamera* camera = graphics_ != nullptr ? graphics_->GetDebugCamera() : nullptr;
    const Vector3 eye = camera != nullptr ? camera->GetPosition() : Vector3{0.0f, 0.0f, 0.0f};
    // 煙は普通の半透明、炎と火花は加算で重ねるほど明るくする。
    for (ParticleGroup* group : {&dust_, &smoke_, &fire_, &embers_, &sparks_}) {
        if (group->texture < 0 || group->particles.empty()) {
            continue;
        }
        renderBuffer_.clear();
        for (const Particle& p : group->particles) {
            const float k = Saturate(p.age / p.lifetime);
            ParticleRenderData data;
            data.position = p.position;
            const float size = Lerp(p.startSize, p.endSize, k);
            data.size = {size, size};
            data.rotation = p.rotation;
            data.color = Lerp(p.startColor, p.endColor, k);
            if (camera != nullptr) {
                const float distance = (p.position - eye).Length();
                data.color.a *= Saturate((distance - size * 0.3f) / (size * 0.8f + 1.0f));
            }
            renderBuffer_.push_back(data);
            if (p.streak) {
                // 進む向きの後ろへ、少しずつ小さく暗い点を並べて光の尾にする。
                for (int j = 1; j <= 4; ++j) {
                    ParticleRenderData tail = data;
                    tail.position = p.position - p.velocity * (0.009f * j);
                    tail.size = {size * (1.0f - 0.16f * j), size * (1.0f - 0.16f * j)};
                    tail.color.a *= 1.0f - 0.2f * j;
                    renderBuffer_.push_back(tail);
                }
            }
        }
        particleDrawer_->Draw(renderBuffer_, group->texture, group->blend);
    }
}

void ExplosionComponent::DestroyEverything() {
    GameObject* owner = GetOwner();
    if (owner == nullptr || owner->GetScene() == nullptr) {
        return;
    }
    Scene* scene = owner->GetScene();
    for (const Piece& piece : pieces_) {
        scene->DestroyGameObject(piece.object);
    }
    pieces_.clear();
    if (lightObject_ != 0) {
        scene->DestroyGameObject(lightObject_);
        lightObject_ = 0;
        light_ = nullptr;
    }
    if (blastId_ != 0) {
        ExplosionSystem::Remove(blastId_);
        blastId_ = 0;
    }
}

void ExplosionComponent::OnDestroy() {
    DestroyEverything();
}
