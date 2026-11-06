#pragma once
#include <span>
#include <string>

// Stable IDs are serialized; the same metadata drives validation, template UI and Inspector.
template <class T> struct ControllerFloatField {
    const char* id;
    const char* label;
    const char* category;
    const char* description;
    float T::* member;
    float minimum, maximum, step;
};
template <class T> struct ControllerBoolField {
    const char* id;
    const char* label;
    const char* category;
    const char* description;
    bool T::* member;
};
#define MOTOR_FLOATS(X)                                                                            \
    X(skinWidth, .02f, .001f, .2f, .001f, "判定の余白", "当たり判定", "壁・床との間に保つ距離")    \
    X(slopeLimit, 45, 0, 80, .5f, "最大登坂角度", "当たり判定", "歩ける床の傾き（度）")            \
    X(groundProbe, .08f, .005f, .5f, .005f, "接地確認距離", "当たり判定", "足元の床を調べる距離")  \
    X(groundSnap, .25f, 0, 1, .01f, "床への吸着距離", "当たり判定", "下り坂で接地を維持する距離")  \
    X(stepHeight, .3f, 0, 1, .01f, "段差の高さ", "当たり判定", "接地中に乗り越える段差の上限")     \
    X(speed, 5, 0, 100, .1f, "移動速度", "移動", "通常移動の最高速度")                             \
    X(acceleration, 30, 0, 1000, .5f, "加速度", "移動", "0なら瞬時に最高速度へ変更")               \
    X(deceleration, 40, 0, 1000, .5f, "減速度", "移動", "0なら入力を離すと瞬時に停止")             \
    X(airControl, .5f, 0, 1, .01f, "空中操作率", "移動", "空中で加速・減速できる割合")             \
    X(runMultiplier, 1.6f, 1, 5, .05f, "走行倍率", "移動", "走行入力中の速度倍率")                 \
    X(externalDrag, 5, 0, 100, .1f, "ノックバック減衰", "移動",                                    \
      "外部から加わった水平速度の減衰率")                                                          \
    X(jumpSpeed, 6, 0, 40, .1f, "ジャンプ速度", "ジャンプ", "ジャンプ開始時の上向き速度")          \
    X(coyoteTime, .1f, 0, 1, .01f, "コヨーテタイム", "ジャンプ",                                   \
      "足場を離れた後のジャンプ受付秒数")                                                          \
    X(jumpBuffer, .12f, 0, 1, .01f, "先行入力時間", "ジャンプ",                                    \
      "着地前のジャンプ入力を保持する秒数")                                                        \
    X(jumpCut, .5f, 0, 1, .01f, "早離し時の速度倍率", "ジャンプ",                                  \
      "ボタンを離した瞬間の上向き速度に掛ける値")                                                  \
    X(riseGravity, 1, 0, 10, .05f, "上昇時の重力倍率", "ジャンプ", "上昇中に使う重力倍率")         \
    X(fallGravity, 1.8f, 0, 10, .05f, "落下時の重力倍率", "ジャンプ", "落下中に使う重力倍率")      \
    X(dashSpeed, 14, 0, 100, .1f, "ダッシュ速度", "ダッシュ", "ダッシュ中の最高速度")              \
    X(dashDuration, .15f, .01f, 5, .01f, "ダッシュ時間", "ダッシュ", "ダッシュを継続する秒数")     \
    X(dashCooldown, .6f, 0, 30, .01f, "再使用待ち時間", "ダッシュ", "ダッシュ終了後の待機秒数")
#define MOTOR_BOOLS(X)                                                                             \
    X(collisionMovement, true, "カプセル移動", "当たり判定",                                       \
      "カプセルで移動先を調べてから位置を更新")                                                    \
    X(slideOnSteepSlope, true, "急斜面で滑る", "当たり判定", "登れない斜面を重力で滑り降りる")     \
    X(stepDuringDash, false, "ダッシュ中の段差乗り越え", "当たり判定",                             \
      "ダッシュ中も小さな段差を乗り越える")                                                        \
    X(followMovingGround, true, "移動床に追従", "当たり判定", "接地相手の移動・回転に追従")        \
    X(controlsEnabled, true, "操作を有効", "移動", "操作による速度を有効にする。外力・重力は維持") \
    X(horizontalOnly, false, "横移動のみ", "移動", "XY平面のX方向だけを入力として使う")            \
    X(jumpEnabled, true, "ジャンプを有効", "ジャンプ", "接地・空中ジャンプを使用")                 \
    X(variableJump, true, "可変ジャンプ", "ジャンプ", "ボタンを早く離すと低く跳ぶ")                \
    X(dashEnabled, true, "ダッシュを有効", "ダッシュ", "ダッシュ要求を受け付ける")                 \
    X(airDash, false, "空中ダッシュ", "ダッシュ", "空中でもダッシュ可能")                          \
    X(dashForward, false, "向いている方向へダッシュ", "ダッシュ",                                  \
      "無効なら入力方向。無入力なら直前の方向")                                                    \
    X(dashGravity, false, "ダッシュ中も重力を使用", "ダッシュ", "無効ならダッシュ中の重力を抑える")
#define CAMERA_FLOATS(X)                                                                           \
    X(sharpness, 8, 0, 100, .1f, "追従の速さ", "カメラ", "指数補間の速さ。0なら即座に追従")        \
    X(lookAhead, .15f, 0, 2, .01f, "先読み時間", "カメラ", "移動速度から先読み位置を計算する秒数") \
    X(deadZoneX, 0, 0, 20, .05f, "横のデッドゾーン", "カメラ", "この範囲では追従位置を動かさない") \
    X(deadZoneY, 0, 0, 20, .05f, "縦のデッドゾーン", "カメラ", "この範囲では追従位置を動かさない") \
    X(distance, 7.28f, .1f, 200, .1f, "距離／2Dズーム", "カメラ",                                  \
      "カメラ距離。2Dでは平行投影の表示範囲に影響")                                                \
    X(height, .9f, -20, 20, .05f, "注視点の高さ", "カメラ", "プレイヤーの原点からの高さ")          \
    X(shoulder, 0, -10, 10, .05f, "肩越し位置", "カメラ", "三人称カメラを左右にずらす距離")        \
    X(eyeHeight, 1.6f, -10, 20, .05f, "一人称の目の高さ", "カメラ", "一人称カメラの高さ")          \
    X(fov, 1.05f, .1f, 2.6f, .01f, "視野角（rad）", "視点", "透視投影の縦方向の視野角")            \
    X(sensitivity, .0025f, 0, .1f, .0001f, "マウス感度", "視点",                                   \
      "1カウントあたりのラジアン。FPSに依存しない")                                                \
    X(stickSpeed, 2.2f, 0, 10, .05f, "スティック視点速度", "視点", "1秒あたりのラジアン")          \
    X(minPitch, -1.4f, -1.55f, 1.55f, .01f, "上下角度の下限", "視点", "上向き側の限界角度")        \
    X(maxPitch, 1.4f, -1.55f, 1.55f, .01f, "上下角度の上限", "視点", "下向き側の限界角度")         \
    X(collisionRadius, .2f, 0, 2, .01f, "障害物判定の幅", "カメラ",                                \
      "中央と周辺のレイで調べる半径")                                                              \
    X(minX, -10000, -10000, 10000, 1, "境界 最小X", "境界", "追従する注視点の最小X")               \
    X(maxX, 10000, -10000, 10000, 1, "境界 最大X", "境界", "追従する注視点の最大X")                \
    X(minY, -10000, -10000, 10000, 1, "境界 最小Y", "境界", "追従する注視点の最小Y")               \
    X(maxY, 10000, -10000, 10000, 1, "境界 最大Y", "境界", "追従する注視点の最大Y")                \
    X(minZ, -10000, -10000, 10000, 1, "境界 最小Z", "境界", "追従する注視点の最小Z")               \
    X(maxZ, 10000, -10000, 10000, 1, "境界 最大Z", "境界", "追従する注視点の最大Z")
#define CAMERA_BOOLS(X)                                                                            \
    X(automaticUpdate, true, "自動更新", "カメラ",                                                 \
      "無効ならVisual Scriptのカメラ更新ノードで更新")                                             \
    X(invertY, false, "上下反転", "視点", "縦方向の視点操作を反転")                                \
    X(lockPointer, false, "ポインターを固定", "視点",                                              \
      "左クリックで固定、Escで解放。無効なら右ドラッグ")                                           \
    X(avoidObstacles, true, "障害物を避ける", "カメラ", "三人称のカメラを壁の手前へ移動")          \
    X(boundsEnabled, false, "ステージ境界を使用", "境界", "注視点を指定した範囲内に制限")

#define DECLARE_FLOAT(id, initial, low, high, step, label, cat, tip) float id = initial;
#define DECLARE_BOOL(id, initial, label, cat, tip) bool id = initial;
struct CharacterMotorSettings {
    MOTOR_FLOATS(DECLARE_FLOAT)
    MOTOR_BOOLS(DECLARE_BOOL)
    int plane = 1;     // 0=XY, 1=XZ
    int reference = 0; // 0=World, 1=Camera, 2=Object
    int extraJumps = 0;
    std::string ToJson() const;
    bool Validate(std::string& error) const;
    static bool FromJson(const std::string& text, CharacterMotorSettings& out, std::string& error);
    static std::span<const ControllerFloatField<CharacterMotorSettings>> Floats();
    static std::span<const ControllerBoolField<CharacterMotorSettings>> Bools();
};
struct PlayerCameraSettings {
    CAMERA_FLOATS(DECLARE_FLOAT)
    CAMERA_BOOLS(DECLARE_BOOL)
    int mode = 2; // TopDown2D, Platformer2D, ThirdPerson, FirstPerson
    std::string ToJson() const;
    bool Validate(std::string& error) const;
    static bool FromJson(const std::string& text, PlayerCameraSettings& out, std::string& error);
    static std::span<const ControllerFloatField<PlayerCameraSettings>> Floats();
    static std::span<const ControllerBoolField<PlayerCameraSettings>> Bools();
};
#undef DECLARE_FLOAT
#undef DECLARE_BOOL
