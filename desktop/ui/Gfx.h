// SPDX-License-Identifier: GPL-3.0-or-later
// Gfx.h — Types graphiques portables et « toile » de dessin abstraite
//
// L'interface (desktop/ui/AppCore.cpp) dessine tout en DIP (pixels logiques, 96 par pouce) à travers
// cette toile. Chaque plateforme la réalise : Direct2D + DirectWrite sous Windows
// (windows/src/WinMain.cpp), QPainter sous Linux (linux/src/QtMain.cpp). La mise en page et le dessin
// sont ainsi écrits une seule fois et identiques sur les deux systèmes.
#pragma once

#include <cstdint>
#include <string>

namespace ui {

struct PointF { float x = 0, y = 0; };
struct SizeF  { float width = 0, height = 0; };
struct RectF  { float left = 0, top = 0, right = 0, bottom = 0; };
struct ColorF { float r = 0, g = 0, b = 0, a = 1; };

constexpr ColorF hex(uint32_t v, float a = 1.f) {
    return ColorF{ ((v >> 16) & 255) / 255.f, ((v >> 8) & 255) / 255.f, (v & 255) / 255.f, a };
}

enum class TextAlign { Leading, Center, Trailing };
enum class ParaAlign { Near, Center, Far };
enum class FontWeight { Normal, SemiBold, Bold };
enum class FontFamily { Ui, Symbol, Emoji };
using FontId = int;

class Canvas {
public:
    virtual ~Canvas() = default;

    // Polices : la toile garde un cache, un même jeu de paramètres renvoie le même identifiant
    virtual FontId font(float sizeDip, FontWeight weight, FontFamily family = FontFamily::Ui) = 0;

    virtual void clear(ColorF c) = 0;
    virtual void fillRect(const RectF& r, ColorF c) = 0;
    virtual void strokeRect(const RectF& r, ColorF c, float width) = 0;
    virtual void fillRoundRect(const RectF& r, float radius, ColorF c) = 0;
    virtual void strokeRoundRect(const RectF& r, float radius, ColorF c, float width) = 0;   // trait centré sur r
    virtual void fillEllipse(PointF center, float rx, float ry, ColorF c) = 0;
    virtual void strokeEllipse(PointF center, float rx, float ry, ColorF c, float width) = 0;
    // Disque rempli d'un dégradé radial (c0 au centre du dégradé, c1 au bord), avec opacité globale
    virtual void fillRadialDisc(PointF center, float radius, PointF gradCenter, float gradRadius,
                                ColorF c0, ColorF c1, float opacity) = 0;
    virtual void line(PointF a, PointF b, ColorF c, float width) = 0;
    virtual void polyline(const PointF* pts, int n, ColorF c, float width) = 0;

    // Texte dans un rectangle ; wrap = retour à la ligne (sinon une seule ligne)
    virtual void text(const std::wstring& s, const RectF& r, FontId f, ColorF c, TextAlign align,
                      ParaAlign palign, bool wrap, bool colorFont) = 0;
    virtual SizeF measure(const std::wstring& s, FontId f, float maxWidth, bool wrap) = 0;

    // Pièce d'échecs : glyphe Unicode plein (♟♞♝♜♛♚, type 0 = pion … 5 = roi, ordre de
    // PieceType) centré sur 'center', d'une hauteur d'em 'em'. Trois passes, dans l'ordre de la
    // version web : ombre décalée d'un pixel vers le bas, contour de 'strokeW' DIP SOUS le
    // remplissage (seule sa moitié extérieure se voit), puis remplissage. Opacité globale.
    virtual void chessPiece(int type, PointF center, float em, ColorF fill, ColorF stroke, float strokeW,
                            ColorF shadow, float opacity) = 0;

    virtual void pushClip(const RectF& r) = 0;
    virtual void pushRoundClip(const RectF& r, float radius) = 0;
    virtual void popClip() = 0;
};

}  // namespace ui
