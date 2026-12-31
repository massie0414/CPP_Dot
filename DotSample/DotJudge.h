// 内積による前後判定
#pragma once

#include <cmath>
#include <numbers>

namespace DotJudge
{
    struct Vec2
    {
        float x = 0.0f;
        float y = 0.0f;
    };

    inline Vec2 operator+(Vec2 a, Vec2 b) { return { a.x + b.x, a.y + b.y }; }
    inline Vec2 operator-(Vec2 a, Vec2 b) { return { a.x - b.x, a.y - b.y }; }
    inline Vec2 operator*(Vec2 v, float s) { return { v.x * s, v.y * s }; }

    // 内積: A・B = |A||B|cosθ
    inline float Dot(Vec2 a, Vec2 b)
    {
        return a.x * b.x + a.y * b.y;
    }

    // 外積 (2D): 符号で左右がわかる
    inline float Cross(Vec2 a, Vec2 b)
    {
        return a.x * b.y - a.y * b.x;
    }

    inline float Length(Vec2 v)
    {
        return std::sqrt(Dot(v, v));
    }

    // 長さがほぼ0のベクトルは向きを定義できない
    inline bool IsNearlyZero(Vec2 v)
    {
        return Length(v) < 0.0001f;
    }

    // 長さを1にする。IsNearlyZero()でないことを確認してから呼ぶ。
    inline Vec2 Normalize(Vec2 v)
    {
        return v * (1.0f / Length(v));
    }

    inline float ToRadians(float degrees)
    {
        return degrees * std::numbers::pi_v<float> / 180.0f;
    }

    inline float ToDegrees(float radians)
    {
        return radians * 180.0f / std::numbers::pi_v<float>;
    }

    enum class Direction
    {
        Front, // 前方
        Side,  // 真横
        Back,  // 後方
    };

    // 浮動小数点の誤差があるため、0との厳密な比較はせず、ごく狭い幅を真横とみなす
    inline constexpr float kSideTolerance = 0.005f;

    // 前後判定: 内積の符号を調べる
    inline Direction JudgeDirection(float dot)
    {
        if (dot > kSideTolerance)
        {
            return Direction::Front;
        }
        if (dot < -kSideTolerance)
        {
            return Direction::Back;
        }
        return Direction::Side;
    }

    // 視野角の判定: 正面から左右halfAngle度以内か (両方のベクトルが正規化済みの場合)
    inline bool IsInViewAngle(float dot, float halfAngleDegrees)
    {
        return dot >= std::cos(ToRadians(halfAngleDegrees));
    }

    // 背後攻撃の判定: 真後ろから60度以内か (両方のベクトルが正規化済みの場合)
    inline constexpr float kBackAttackDot = -0.5f;

    inline bool CanBackAttack(float dot)
    {
        return dot < kBackAttackDot;
    }
}
