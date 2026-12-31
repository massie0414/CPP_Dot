// 内積による前後判定サンプル (Win32 + GDI+)
//
// 敵 (自分) の前方向と、敵からプレイヤー (対象) への方向の内積を求め、
// 前後・視野・背後攻撃の判定結果を画面に表示します。
//
// 座標はXが右、Yが下に向かって増える画面座標です。

#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <objidl.h>
#include <dwmapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <string>

// NOMINMAXを定義するとGDI+のヘッダーがmin/maxを見つけられないため補う
namespace Gdiplus
{
    using std::max;
    using std::min;
}
#include <gdiplus.h>

#include "DotJudge.h"

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "dwmapi.lib")

using namespace Gdiplus;
using DotJudge::Direction;
using DotJudge::Vec2;

namespace
{
    // 画面はこの大きさを基準に設計し、ウィンドウサイズに合わせて拡大縮小する
    constexpr float kCanvasWidth = 1280.0f;
    constexpr float kCanvasHeight = 720.0f;

    // 左側のフィールド
    constexpr float kFieldLeft = 40.0f;
    constexpr float kFieldTop = 104.0f;
    constexpr float kFieldWidth = 640.0f;
    constexpr float kFieldHeight = 548.0f;

    // 右側のパネル
    constexpr float kPanelLeft = 700.0f;
    constexpr float kPanelWidth = 540.0f;

    constexpr Vec2 kEnemyPosition = { 360.0f, 378.0f };
    constexpr float kCharacterRadius = 20.0f;
    constexpr float kViewDistance = 220.0f;      // 視野の距離制限
    constexpr float kOrbitSpeed = 40.0f;         // プレイヤーが敵の周りを回る速さ (度/秒)
    constexpr float kSnapDistance = 8.0f;        // これより近くへドラッグしたら敵と同じ位置にする

    constexpr Vec2 kStartPosition = { 520.0f, 378.0f };
    constexpr float kStartForwardAngle = -30.0f;
    constexpr float kStartHalfViewAngle = 30.0f;

    // 状態
    Vec2 g_playerPosition = kStartPosition;
    float g_forwardAngle = kStartForwardAngle;   // 敵の向き (度)。0が右、90が下。
    float g_halfViewAngle = kStartHalfViewAngle; // 正面から片側の視野角 (度)
    bool g_paused = false;
    bool g_dragging = false;

    const Color kTextColor(255, 235, 238, 245);
    const Color kSubTextColor(255, 160, 168, 185);
    const Color kPanelColor(255, 36, 41, 54);
    const Color kLineColor(255, 74, 82, 102);
    const Color kFrontColor(255, 84, 190, 255);
    const Color kBackColor(255, 255, 122, 105);
    const Color kSideColor(255, 255, 214, 92);
    const Color kViewColor(255, 120, 220, 130);

    Color WithAlpha(const Color& color, BYTE alpha)
    {
        return Color(alpha, color.GetR(), color.GetG(), color.GetB());
    }

    // ------------------------------------------------------------
    // 判定
    // ------------------------------------------------------------
    struct JudgeResult
    {
        Vec2 forward;           // 敵の前方向 (単位ベクトル)
        Vec2 toPlayer;          // 敵からプレイヤーへの方向 (単位ベクトル)
        float distance = 0.0f;
        bool hasDirection = false; // 同じ位置にいると方向を定義できない
        float dot = 0.0f;
        float cross = 0.0f;
        float angle = 0.0f;     // 2つのベクトルのなす角 (度)
        Direction direction = Direction::Side;
        bool inView = false;
        bool canBackAttack = false;
    };

    // ★ ここがポイント: 前方向と対象への方向の内積を求め、その値で判定する
    JudgeResult Judge()
    {
        JudgeResult result;
        const float radians = DotJudge::ToRadians(g_forwardAngle);
        result.forward = { std::cos(radians), std::sin(radians) };

        const Vec2 toPlayer = g_playerPosition - kEnemyPosition;
        result.distance = DotJudge::Length(toPlayer);
        if (DotJudge::IsNearlyZero(toPlayer))
        {
            return result;
        }

        result.hasDirection = true;
        result.toPlayer = DotJudge::Normalize(toPlayer);
        // 誤差で範囲をわずかに超えるとacosが計算できないため、-1～1に収める
        result.dot = std::clamp(DotJudge::Dot(result.forward, result.toPlayer), -1.0f, 1.0f);
        result.cross = DotJudge::Cross(result.forward, result.toPlayer);
        result.angle = DotJudge::ToDegrees(std::acos(result.dot));

        result.direction = DotJudge::JudgeDirection(result.dot);
        result.inView = DotJudge::IsInViewAngle(result.dot, g_halfViewAngle)
            && result.distance <= kViewDistance;
        result.canBackAttack = DotJudge::CanBackAttack(result.dot);
        return result;
    }

    const wchar_t* DirectionName(const JudgeResult& result)
    {
        if (!result.hasDirection)
        {
            return L"判定不可";
        }
        switch (result.direction)
        {
        case Direction::Front: return L"前方";
        case Direction::Back:  return L"後方";
        default:               return L"真横";
        }
    }

    Color DirectionColor(const JudgeResult& result)
    {
        if (!result.hasDirection)
        {
            return kSubTextColor;
        }
        switch (result.direction)
        {
        case Direction::Front: return kFrontColor;
        case Direction::Back:  return kBackColor;
        default:               return kSideColor;
        }
    }

    // ------------------------------------------------------------
    // 更新
    // ------------------------------------------------------------
    void Update(float deltaTime)
    {
        if (g_paused || g_dragging)
        {
            return;
        }

        // 敵との距離を保ったまま、プレイヤーを敵の周りで回転させる
        const float radians = DotJudge::ToRadians(kOrbitSpeed * deltaTime);
        const float c = std::cos(radians);
        const float s = std::sin(radians);
        const Vec2 v = g_playerPosition - kEnemyPosition;
        g_playerPosition = kEnemyPosition + Vec2{ v.x * c - v.y * s, v.x * s + v.y * c };
    }

    void Reset()
    {
        g_playerPosition = kStartPosition;
        g_forwardAngle = kStartForwardAngle;
        g_halfViewAngle = kStartHalfViewAngle;
        g_paused = false;
    }

    void RotateForward(float degrees)
    {
        g_forwardAngle = std::remainder(g_forwardAngle + degrees, 360.0f);
    }

    void ChangeViewAngle(float degrees)
    {
        g_halfViewAngle = std::clamp(g_halfViewAngle + degrees, 5.0f, 85.0f);
    }

    void OnKeyDown(HWND hwnd, WPARAM key)
    {
        switch (key)
        {
        case VK_SPACE:  g_paused = !g_paused; break;
        case 'R':       Reset(); break;
        case VK_LEFT:   RotateForward(-5.0f); break;
        case VK_RIGHT:  RotateForward(5.0f); break;
        case VK_UP:     ChangeViewAngle(5.0f); break;
        case VK_DOWN:   ChangeViewAngle(-5.0f); break;
        case VK_ESCAPE: DestroyWindow(hwnd); break;
        }
    }

    // ------------------------------------------------------------
    // 画面の拡大縮小 (縦横比を保って中央に表示)
    // ------------------------------------------------------------
    struct ViewTransform
    {
        float scale = 1.0f;
        float offsetX = 0.0f;
        float offsetY = 0.0f;
    };

    ViewTransform GetViewTransform(HWND hwnd)
    {
        RECT rect;
        GetClientRect(hwnd, &rect);
        const float width = static_cast<float>(rect.right);
        const float height = static_cast<float>(rect.bottom);

        ViewTransform view;
        view.scale = std::max(std::min(width / kCanvasWidth, height / kCanvasHeight), 0.001f);
        view.offsetX = (width - kCanvasWidth * view.scale) * 0.5f;
        view.offsetY = (height - kCanvasHeight * view.scale) * 0.5f;
        return view;
    }

    Vec2 ClientToCanvas(HWND hwnd, LPARAM lParam)
    {
        const ViewTransform view = GetViewTransform(hwnd);
        return {
            (GET_X_LPARAM(lParam) - view.offsetX) / view.scale,
            (GET_Y_LPARAM(lParam) - view.offsetY) / view.scale };
    }

    bool IsInField(Vec2 p)
    {
        return p.x >= kFieldLeft && p.x <= kFieldLeft + kFieldWidth
            && p.y >= kFieldTop && p.y <= kFieldTop + kFieldHeight;
    }

    void MovePlayer(Vec2 position)
    {
        position.x = std::clamp(position.x, kFieldLeft + kCharacterRadius, kFieldLeft + kFieldWidth - kCharacterRadius);
        position.y = std::clamp(position.y, kFieldTop + kCharacterRadius, kFieldTop + kFieldHeight - kCharacterRadius);

        // 「同じ位置」の場合を試しやすいように、ごく近くでは敵の位置に合わせる
        if (DotJudge::Length(position - kEnemyPosition) < kSnapDistance)
        {
            position = kEnemyPosition;
        }
        g_playerPosition = position;
    }

    // ------------------------------------------------------------
    // 描画
    // ------------------------------------------------------------
    void DrawTextAt(Graphics& g, const std::wstring& text, float x, float y, float size,
        const Color& color, StringAlignment align = StringAlignmentNear, INT style = FontStyleRegular)
    {
        const Font font(L"Yu Gothic UI", size, style, UnitPixel);
        const SolidBrush brush(color);
        StringFormat format(StringFormat::GenericTypographic());
        format.SetAlignment(align);
        g.DrawString(text.c_str(), -1, &font, PointF(x, y), &format, &brush);
    }

    // 符号付き小数2桁。「-0.00」にならないように丸めてから文字列にする。
    std::wstring Signed(float value)
    {
        const float rounded = std::round(value * 100.0f) / 100.0f;
        return std::format(L"{:+.2f}", rounded == 0.0f ? 0.0f : rounded);
    }

    void FillCircle(Graphics& g, const Color& color, Vec2 center, float radius)
    {
        const SolidBrush brush(color);
        g.FillEllipse(&brush, center.x - radius, center.y - radius, radius * 2.0f, radius * 2.0f);
    }

    // centerAngleを中心に、左右halfAngle度ずつの扇形
    void FillSector(Graphics& g, const Color& color, Vec2 center, float radius, float centerAngle, float halfAngle)
    {
        const SolidBrush brush(color);
        g.FillPie(&brush, center.x - radius, center.y - radius, radius * 2.0f, radius * 2.0f,
            centerAngle - halfAngle, halfAngle * 2.0f);
    }

    void DrawArrow(Graphics& g, const Color& color, Vec2 from, Vec2 to, float width)
    {
        AdjustableArrowCap cap(4.0f, 4.0f, TRUE);
        Pen pen(color, width);
        pen.SetCustomEndCap(&cap);
        g.DrawLine(&pen, from.x, from.y, to.x, to.y);
    }

    // 左側: 上から見たフィールド
    void DrawField(Graphics& g, const JudgeResult& result)
    {
        constexpr float farAway = 1000.0f; // フィールドの外まで届く長さ
        const RectF field(kFieldLeft, kFieldTop, kFieldWidth, kFieldHeight);
        const SolidBrush panel(kPanelColor);
        g.FillRectangle(&panel, field);

        const GraphicsState state = g.Save();
        g.SetClip(field);

        // 前方と後方の領域。真横の線が境界になる。
        FillSector(g, WithAlpha(kFrontColor, 32), kEnemyPosition, farAway, g_forwardAngle, 90.0f);
        FillSector(g, WithAlpha(kBackColor, 32), kEnemyPosition, farAway, g_forwardAngle + 180.0f, 90.0f);

        // 背後攻撃が可能な範囲と視野
        FillSector(g, WithAlpha(kBackColor, result.canBackAttack ? 90 : 40),
            kEnemyPosition, farAway, g_forwardAngle + 180.0f, 60.0f);
        FillSector(g, WithAlpha(kViewColor, result.inView ? 130 : 60),
            kEnemyPosition, kViewDistance, g_forwardAngle, g_halfViewAngle);

        const Vec2 forward = result.forward;
        const Vec2 side = { -forward.y, forward.x };

        // 真横の線 (Dot = 0) と前後の軸
        Pen sidePen(kSideColor, 2.0f);
        sidePen.SetDashStyle(DashStyleDash);
        const Vec2 side1 = kEnemyPosition - side * farAway;
        const Vec2 side2 = kEnemyPosition + side * farAway;
        g.DrawLine(&sidePen, side1.x, side1.y, side2.x, side2.y);

        const Pen axisPen(kLineColor, 1.5f);
        const Vec2 axis1 = kEnemyPosition - forward * farAway;
        const Vec2 axis2 = kEnemyPosition + forward * farAway;
        g.DrawLine(&axisPen, axis1.x, axis1.y, axis2.x, axis2.y);

        const Color playerColor = DirectionColor(result);
        if (result.hasDirection)
        {
            // プレイヤーから前後の軸に下ろした垂線。軸のどちら側に落ちるかが内積の符号になる。
            const Vec2 foot = kEnemyPosition + forward * (result.dot * result.distance);
            Pen footPen(WithAlpha(playerColor, 200), 1.5f);
            footPen.SetDashStyle(DashStyleDot);
            g.DrawLine(&footPen, g_playerPosition.x, g_playerPosition.y, foot.x, foot.y);
            FillCircle(g, playerColor, foot, 5.0f);

            // ToTarget
            const float arrowLength = result.distance - kCharacterRadius;
            if (arrowLength > kCharacterRadius)
            {
                DrawArrow(g, playerColor, kEnemyPosition, kEnemyPosition + result.toPlayer * arrowLength, 3.0f);
            }
        }

        // Forward
        DrawArrow(g, kTextColor, kEnemyPosition, kEnemyPosition + forward * 100.0f, 5.0f);
        // 文字は矢印の横に置く。プレイヤーの矢印と重ならないように、反対側を選ぶ。
        const float labelOffset = (20.0f + 20.0f * std::abs(side.x)) * (result.cross > 0.0f ? -1.0f : 1.0f);
        const Vec2 forwardLabel = kEnemyPosition + forward * 72.0f + side * labelOffset;
        DrawTextAt(g, L"Forward", forwardLabel.x, forwardLabel.y - 10.0f, 16.0f, kTextColor,
            StringAlignmentCenter, FontStyleBold);

        // 敵 (自分)
        FillCircle(g, Color(255, 24, 27, 36), kEnemyPosition, kCharacterRadius + 3.0f);
        FillCircle(g, Color(255, 196, 140, 255), kEnemyPosition, kCharacterRadius);
        DrawTextAt(g, L"敵", kEnemyPosition.x, kEnemyPosition.y - 12.0f, 18.0f, Color(255, 24, 27, 36),
            StringAlignmentCenter, FontStyleBold);
        if (result.inView)
        {
            DrawTextAt(g, L"！", kEnemyPosition.x, kEnemyPosition.y - 66.0f, 36.0f, kSideColor,
                StringAlignmentCenter, FontStyleBold);
        }

        // プレイヤー (対象)
        FillCircle(g, Color(255, 24, 27, 36), g_playerPosition, kCharacterRadius + 3.0f);
        FillCircle(g, playerColor, g_playerPosition, kCharacterRadius);
        DrawTextAt(g, L"P", g_playerPosition.x, g_playerPosition.y - 12.0f, 18.0f, Color(255, 24, 27, 36),
            StringAlignmentCenter, FontStyleBold);

        g.Restore(state);

        // 凡例
        const SolidBrush legend(WithAlpha(kPanelColor, 220));
        g.FillRectangle(&legend, kFieldLeft + 8.0f, kFieldTop + 8.0f, 366.0f, 30.0f);
        DrawTextAt(g, L"■ 前方", kFieldLeft + 16.0f, kFieldTop + 12.0f, 16.0f, kFrontColor);
        DrawTextAt(g, L"■ 後方", kFieldLeft + 86.0f, kFieldTop + 12.0f, 16.0f, kBackColor);
        DrawTextAt(g, L"■ 視野", kFieldLeft + 156.0f, kFieldTop + 12.0f, 16.0f, kViewColor);
        DrawTextAt(g, L"- - 真横（Dot = 0）", kFieldLeft + 226.0f, kFieldTop + 12.0f, 16.0f, kSideColor);
        DrawTextAt(g, L"濃い赤：背後攻撃が可能な範囲", kFieldLeft + 16.0f, kFieldTop + kFieldHeight - 34.0f, 16.0f, kSubTextColor);
    }

    // 右上: 計算の内容
    void DrawCalculation(Graphics& g, const JudgeResult& result)
    {
        constexpr float top = 104.0f;
        const SolidBrush panel(kPanelColor);
        g.FillRectangle(&panel, kPanelLeft, top, kPanelWidth, 158.0f);

        constexpr float x = kPanelLeft + 20.0f;
        const Vec2 f = result.forward;
        const Vec2 t = result.toPlayer;
        DrawTextAt(g, std::format(L"Forward　= ({}, {})", Signed(f.x), Signed(f.y)), x, top + 14.0f, 18.0f, kTextColor);
        if (!result.hasDirection)
        {
            DrawTextAt(g, L"ToTarget = (0, 0)", x, top + 44.0f, 18.0f, kSubTextColor);
            DrawTextAt(g, L"同じ位置にいるため、方向を定義できません", x, top + 100.0f, 20.0f, kSideColor);
            return;
        }

        const Color color = DirectionColor(result);
        DrawTextAt(g, std::format(L"ToTarget = ({}, {})　※正規化済み", Signed(t.x), Signed(t.y)), x, top + 44.0f, 18.0f, color);
        DrawTextAt(g, std::format(L"Dot = ({} × {}) + ({} × {})", Signed(f.x), Signed(t.x), Signed(f.y), Signed(t.y)),
            x, top + 74.0f, 18.0f, kSubTextColor);
        DrawTextAt(g, std::format(L"Dot = {}", Signed(result.dot)), x, top + 104.0f, 34.0f, color,
            StringAlignmentNear, FontStyleBold);
        DrawTextAt(g, std::format(L"θ = {:.0f}°", result.angle), kPanelLeft + kPanelWidth - 20.0f, top + 104.0f, 34.0f,
            kTextColor, StringAlignmentFar, FontStyleBold);
    }

    // 右中: 横軸θ、縦軸Dot (= cosθ) のグラフ
    void DrawGraph(Graphics& g, const JudgeResult& result)
    {
        constexpr float top = 274.0f;
        constexpr float left = kPanelLeft + 56.0f;
        constexpr float width = 340.0f;
        constexpr float halfHeight = 74.0f;
        constexpr float centerY = top + 112.0f;

        const SolidBrush panel(kPanelColor);
        g.FillRectangle(&panel, kPanelLeft, top, kPanelWidth, 214.0f);
        DrawTextAt(g, L"角度 θ と内積の関係（Dot = cosθ）", kPanelLeft + 20.0f, top + 8.0f, 16.0f, kTextColor);

        // 正の範囲と負の範囲
        const SolidBrush front(WithAlpha(kFrontColor, 32));
        const SolidBrush back(WithAlpha(kBackColor, 32));
        g.FillRectangle(&front, left, centerY - halfHeight, width, halfHeight);
        g.FillRectangle(&back, left, centerY, width, halfHeight);

        // 目盛り
        const Pen grid(kLineColor, 1.0f);
        for (int degrees = 0; degrees <= 180; degrees += 45)
        {
            const float x = left + width * degrees / 180.0f;
            g.DrawLine(&grid, x, centerY - halfHeight, x, centerY + halfHeight);
            DrawTextAt(g, std::format(L"{}°", degrees), x, centerY + halfHeight + 4.0f, 14.0f, kSubTextColor, StringAlignmentCenter);
        }
        for (int value = -1; value <= 1; ++value)
        {
            DrawTextAt(g, std::format(L"{}", value), left - 10.0f, centerY - halfHeight * value - 10.0f, 14.0f,
                kSubTextColor, StringAlignmentFar);
        }

        // しきい値
        const auto drawThreshold = [&](float value, const Color& color, const std::wstring& label)
        {
            const float y = centerY - halfHeight * value;
            Pen pen(color, 1.5f);
            pen.SetDashStyle(DashStyleDash);
            g.DrawLine(&pen, left, y, left + width, y);
            DrawTextAt(g, label, left + width + 8.0f, y - 10.0f, 14.0f, color);
        };
        const float viewDot = std::cos(DotJudge::ToRadians(g_halfViewAngle));
        drawThreshold(viewDot, kViewColor, std::format(L"視野 {:.3f}", viewDot));
        // 視野を広げたときにラベルが重ならないよう、近いときは真横の数値を省く
        drawThreshold(0.0f, kSideColor, viewDot > 0.25f ? L"真横 0" : L"");
        drawThreshold(DotJudge::kBackAttackDot, kBackColor, L"背後攻撃 -0.5");

        // cosθの曲線
        constexpr int segments = 60;
        PointF points[segments + 1];
        for (int i = 0; i <= segments; ++i)
        {
            const float ratio = static_cast<float>(i) / segments;
            points[i] = PointF(left + width * ratio, centerY - halfHeight * std::cos(DotJudge::ToRadians(180.0f * ratio)));
        }
        const Pen curve(kTextColor, 2.5f);
        g.DrawLines(&curve, points, segments + 1);

        // 現在の値
        if (result.hasDirection)
        {
            const Vec2 current = { left + width * result.angle / 180.0f, centerY - halfHeight * result.dot };
            FillCircle(g, kTextColor, current, 9.0f);
            FillCircle(g, DirectionColor(result), current, 7.0f);
        }
    }

    // 右下: 判定結果
    void DrawResults(Graphics& g, const JudgeResult& result)
    {
        constexpr float top = 500.0f;
        const SolidBrush panel(kPanelColor);
        g.FillRectangle(&panel, kPanelLeft, top, kPanelWidth, 152.0f);

        const auto drawRow = [&](int row, const std::wstring& name, const std::wstring& condition,
            const std::wstring& value, const Color& color)
        {
            const float y = top + 10.0f + 34.0f * row;
            DrawTextAt(g, name, kPanelLeft + 20.0f, y + 2.0f, 18.0f, kTextColor);
            DrawTextAt(g, condition, kPanelLeft + 120.0f, y + 4.0f, 16.0f, kSubTextColor);
            DrawTextAt(g, value, kPanelLeft + kPanelWidth - 20.0f, y, 21.0f, color, StringAlignmentFar, FontStyleBold);
        };

        const wchar_t* sign = !result.hasDirection ? L"方向なし"
            : result.direction == Direction::Front ? L"Dot > 0"
            : result.direction == Direction::Back ? L"Dot < 0" : L"Dot ≒ 0";
        drawRow(0, L"前後", sign, DirectionName(result), DirectionColor(result));

        drawRow(1, L"視野", std::format(L"Dot >= {:.3f}　かつ　距離 {:.0f} <= {:.0f}",
            std::cos(DotJudge::ToRadians(g_halfViewAngle)), result.distance, kViewDistance),
            result.inView ? L"発見！" : L"見えない", result.inView ? kViewColor : kSubTextColor);

        drawRow(2, L"背後攻撃", L"Dot < -0.5",
            result.canBackAttack ? L"可能" : L"不可", result.canBackAttack ? kBackColor : kSubTextColor);

        // Yが下向きの画面座標では、外積が正なら右、負なら左になる
        const bool isCenter = !result.hasDirection || std::abs(result.cross) <= DotJudge::kSideTolerance;
        drawRow(3, L"左右", std::format(L"外積 = {}", Signed(result.cross)),
            isCenter ? L"－" : result.cross > 0.0f ? L"右側" : L"左側", isCenter ? kSubTextColor : kTextColor);
    }

    void DrawScene(Graphics& g)
    {
        const JudgeResult result = Judge();

        DrawTextAt(g, L"内積による前後判定サンプル", 40.0f, 18.0f, 30.0f, kTextColor, StringAlignmentNear, FontStyleBold);
        DrawTextAt(g, L"敵の前方向（Forward）と、敵からプレイヤーへの方向（ToTarget）の内積で判定します。",
            40.0f, 62.0f, 17.0f, kSubTextColor);
        DrawTextAt(g, DirectionName(result), 1240.0f, 14.0f, 36.0f, DirectionColor(result), StringAlignmentFar, FontStyleBold);
        DrawTextAt(g, std::format(L"視野角 {:.0f}°（左右 {:.0f}°）{}", g_halfViewAngle * 2.0f, g_halfViewAngle,
            g_paused ? L"　[一時停止中]" : L""), 1240.0f, 62.0f, 17.0f, kSubTextColor, StringAlignmentFar);

        DrawField(g, result);
        DrawCalculation(g, result);
        DrawGraph(g, result);
        DrawResults(g, result);

        DrawTextAt(g, L"ドラッグ: プレイヤーを移動　　←→: 敵の向き　　↑↓: 視野角　　Space: 一時停止 / 再開　　R: 最初から　　Esc: 終了",
            40.0f, 672.0f, 17.0f, kSubTextColor);
    }

    void OnPaint(HWND hwnd)
    {
        PAINTSTRUCT ps;
        const HDC hdc = BeginPaint(hwnd, &ps);

        RECT rect;
        GetClientRect(hwnd, &rect);
        const int width = rect.right;
        const int height = rect.bottom;

        if (width > 0 && height > 0)
        {
            // ちらつき防止のため、裏画面に描いてからまとめて転送する
            Bitmap backBuffer(width, height, PixelFormat32bppPARGB);
            Graphics g(&backBuffer);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetTextRenderingHint(TextRenderingHintAntiAlias);
            g.Clear(Color(255, 24, 27, 36));

            const ViewTransform view = GetViewTransform(hwnd);
            g.TranslateTransform(view.offsetX, view.offsetY);
            g.ScaleTransform(view.scale, view.scale);
            DrawScene(g);

            Graphics screen(hdc);
            screen.SetCompositingMode(CompositingModeSourceCopy);
            screen.DrawImage(&backBuffer, 0, 0, width, height);
        }

        EndPaint(hwnd, &ps);
    }

    // ------------------------------------------------------------
    // ウィンドウ
    // ------------------------------------------------------------
    LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
    {
        switch (message)
        {
        case WM_KEYDOWN:
            OnKeyDown(hwnd, wParam);
            return 0;
        case WM_LBUTTONDOWN:
        {
            const Vec2 position = ClientToCanvas(hwnd, lParam);
            if (IsInField(position))
            {
                g_dragging = true;
                g_paused = true; // 離した位置で結果を確認できるように止めておく
                SetCapture(hwnd);
                MovePlayer(position);
            }
            return 0;
        }
        case WM_MOUSEMOVE:
            if (g_dragging)
            {
                MovePlayer(ClientToCanvas(hwnd, lParam));
            }
            return 0;
        case WM_LBUTTONUP:
            if (g_dragging)
            {
                ReleaseCapture();
            }
            return 0;
        case WM_CAPTURECHANGED:
            g_dragging = false;
            return 0;
        case WM_PAINT:
            OnPaint(hwnd);
            return 0;
        case WM_ERASEBKGND:
            return 1; // 背景も裏画面で描くので消去しない
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    HWND CreateMainWindow(HINSTANCE instance)
    {
        WNDCLASSEXW wc = { sizeof(wc) };
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = WindowProc;
        wc.hInstance = instance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"DotSampleWindow";
        if (!RegisterClassExW(&wc))
        {
            return nullptr;
        }

        // 描画領域が1280x720 (画面の拡大率を考慮) になるウィンドウサイズを求める
        const UINT dpi = GetDpiForSystem();
        RECT rect = { 0, 0,
            MulDiv(static_cast<int>(kCanvasWidth), dpi, 96),
            MulDiv(static_cast<int>(kCanvasHeight), dpi, 96) };
        AdjustWindowRectExForDpi(&rect, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);

        return CreateWindowExW(0, wc.lpszClassName, L"内積による前後判定サンプル", WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top,
            nullptr, nullptr, instance, nullptr);
    }

    int RunMainLoop(HWND hwnd)
    {
        using Clock = std::chrono::steady_clock;
        auto previousTime = Clock::now();

        while (true)
        {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            {
                if (msg.message == WM_QUIT)
                {
                    return static_cast<int>(msg.wParam);
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }

            // 前のフレームからの経過秒数。ウィンドウ移動中などで
            // 長く止まったときに値が飛ばないよう、上限を設ける。
            const auto currentTime = Clock::now();
            const float deltaTime = std::chrono::duration<float>(currentTime - previousTime).count();
            previousTime = currentTime;
            Update(std::min(deltaTime, 0.1f));

            InvalidateRect(hwnd, nullptr, FALSE);
            UpdateWindow(hwnd);

            // 画面の更新タイミングまで待つ
            if (FAILED(DwmFlush()))
            {
                Sleep(16);
            }
        }
    }
}

int WINAPI wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int showCommand)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    ULONG_PTR gdiplusToken = 0;
    const GdiplusStartupInput startupInput;
    if (GdiplusStartup(&gdiplusToken, &startupInput, nullptr) != Ok)
    {
        return 1;
    }

    int result = 1;
    if (const HWND hwnd = CreateMainWindow(instance))
    {
        ShowWindow(hwnd, showCommand);
        result = RunMainLoop(hwnd);
    }

    GdiplusShutdown(gdiplusToken);
    return result;
}
