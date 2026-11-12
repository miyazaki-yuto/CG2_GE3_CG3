#pragma once

#include "Vector3.h"

#include <cstdint>
#include <vector>

// 爆発の画面効果（衝撃波のゆがみ・フラッシュ・揺れ）に使う、今起きている爆発の一覧。
// ExplosionComponentが毎フレーム書き込み、ExplosionShockwaveFeatureが描画時に読む。
// どちらもメインスレッドから使う。
namespace ExplosionSystem {

struct Blast {
    uint64_t id = 0;
    Vector3 position{};
    // 爆発からの経過秒。
    float age = 0.0f;
    // 1が標準の大きさ。
    float scale = 1.0f;
};

// 新しい爆発を登録し、更新・削除に使う番号を返す。
uint64_t Add(const Vector3& position, float scale);
void Update(uint64_t id, const Vector3& position, float age);
void Remove(uint64_t id);
const std::vector<Blast>& GetBlasts();

// 衝撃波の広がる速さ（m/秒）と、画面のゆがみが続く秒数。
inline constexpr float kShockwaveSpeed = 55.0f;
inline constexpr float kShockwaveSeconds = 2.2f;
// フラッシュが消えるまでの秒数。
inline constexpr float kFlashSeconds = 0.9f;

} // namespace ExplosionSystem
