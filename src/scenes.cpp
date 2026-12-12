#include "scenes.h"
#include "segmenter.h"

#include <QPainter>
#include <QPainterPath>
#include <QRandomGenerator>
#include <cmath>

namespace {
using namespace Scenes;

QColor fade(QColor color, int alpha) {
    color.setAlpha(qBound(0, alpha, 255));
    return color;
}

struct Palette {
    const char *top, *middle, *horizon, *sun;
    const char *land[5];
};

constexpr Palette palettes[] = {
    {"#565186", "#f48673", "#ffcb81", "#ffefba",
        {"#ea8265", "#b65161", "#743960", "#422751", "#1a1938"}},
    {"#080d2c", "#144976", "#81e8d0", "#cefff5",
        {"#4d9bb1", "#367096", "#213d6a", "#12244e", "#07132c"}},
    {"#2b9098", "#93c3b4", "#ffe4a8", "#fff3c9",
        {"#efb36c", "#e6854e", "#c8583b", "#883744", "#52293a"}},
    {"#191348", "#7d50ad", "#ff8c94", "#ffccb0",
        {"#b06895", "#734483", "#472d71", "#271f55", "#111235"}}
};

struct Artist {
    const int style;
    const Palette &colors;
    QRandomGenerator rng;
    QImage image{Width, Height, QImage::Format_RGB32};
    QPainter p{&image};
    double sunX, sunY, radius;
    static constexpr int shore = 504;

    double random(double a, double b) { return a + (b - a) * rng.generateDouble(); }

    Artist(int style, quint32 seed) : style(style), colors(palettes[style]), rng(seed) {
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        sunX = random(215, 412);
        if (rng.bounded(2)) sunX = Width - sunX;
        sunY = random(150, 233);
        radius = random(51, 82);
    }

    void sky() {
        QLinearGradient sky(0, 0, 0, shore);
        sky.setColorAt(0, colors.top);
        sky.setColorAt(.62, colors.middle);
        sky.setColorAt(1, colors.horizon);
        p.fillRect(image.rect(), sky);
        if (style == Aurora || style == City) {
            for (int i = 0; i < 1450; ++i) {
                double size = random(.2, 1.15);
                p.setBrush(fade("#ffffff", rng.bounded(40, 211)));
                p.drawEllipse(QPointF(random(0, Width), random(0, 348)), size, size);
            }
        }
        if (style == Aurora) {
            p.setCompositionMode(QPainter::CompositionMode_Screen);
            for (int n = 0; n < 3; ++n) {
                double a = random(0, 6), b = random(0, 6);
                QColor color(n == 0 ? "#9a60ef" : "#20ffae");
                for (int x = 0; x < Width; ++x) {
                    double y = 206 + 35*n + 62*sin(x*.006+a) + 32*sin(x*.014+b);
                    double k = (1 + sin(x*.009+b))*.38 + random(.08,.25);
                    QLinearGradient light(x, y-245*k, x, y+20);
                    light.setColorAt(0, fade(color,0));
                    light.setColorAt(.84, fade(color,int(180*k)));
                    light.setColorAt(1, fade(color,0));
                    p.fillRect(QRectF(x, y-245*k, 1, 245*k+20), light);
                }
            }
            p.setCompositionMode(QPainter::CompositionMode_SourceOver);
            return;
        }

        QRadialGradient halo(sunX, sunY, radius*4.6);
        halo.setColorAt(0, fade(colors.sun, 163));
        halo.setColorAt(1, fade(colors.sun, 0));
        p.fillRect(image.rect(), halo);
        p.setBrush(QColor(colors.sun));
        p.drawEllipse(QPointF(sunX, sunY), radius, radius);
        // Long, fine cloud banks catch the last light.
        for (int i = 0; i < 19; ++i) {
            double x = random(-90, Width), y = random(55, 325);
            for (int j = 0; j < 5; ++j) {
                p.setBrush(fade(colors.sun, rng.bounded(13, 48)));
                p.drawEllipse(QPointF(x+random(-50, 50), y+random(-11, 11)), random(18, 176), random(.6, 3.2));
            }
        }
    }

    void birds() {
        double x = sunX < Width / 2 ? random(770, 990) : random(250, 400);
        double y = random(107, 178);
        p.setBrush(QColor(colors.land[4]));
        for (int i = -3; i <= 3; ++i) {
            double u = x+i*32 + random(-9, 9), v = y+std::abs(i)*10 + random(-8, 8);
            double s = random(.5, 1.12);
            QPainterPath wing;
            wing.moveTo(u-12*s, v-4*s);
            wing.quadTo(u-5*s, v-4*s, u, v);
            wing.quadTo(u+5*s, v-5*s, u+12*s, v-6*s);
            wing.quadTo(u+3*s, v-2*s, u, v+3*s);
            wing.quadTo(u-3*s, v-s, u-12*s, v-4*s);
            p.drawPath(wing);
        }
    }

    void pine(double x, double y, double h, QColor color) {
        p.setBrush(color);
        p.fillRect(QRectF(x-.015*h,y-h,.03*h,h*1.03),color);
        for (int side : {-1,1}) {
            QPolygonF branch;
            branch << QPointF(x,y-h);
            for (int i=1; i<=14; ++i) {
                double width = side * h * (i+2) * random(.007,.011);
                double v = y-h + i*.064*h;
                branch << QPointF(x+width,v) << QPointF(x+width*.48,v-h*.022);
            }
            branch << QPointF(x,y-h*.09);
            p.drawPolygon(branch);
        }
    }

    void mountains() {
        for (int layer=0; layer<4; ++layer) {
            double a = random(0,6), b = random(0,6), c = random(0,6);
            const double level = 282 + layer*68;
            QColor color(colors.land[layer]);
            QPolygonF ridge;
            double noise=0;
            for (int x=0; x<=Width; ++x) {
                noise = noise*.94 + random(-2.2,2.2);
                double slope = std::abs(x-640)/640.;
                double y = level - 67*slope + (1.-.19*layer)*(63*sin(.009*x+a)
                           + 30*sin(.024*x+b)+11*sin(.057*x+c)+noise+5*sin(.142*x+b));
                if (layer==3) y += 42 - 66*slope;
                ridge << QPointF(x,y);
                if (layer>=2 && x%3==0)
                    pine(x,y+3,random(4,layer==2 ? 11 : 30),color);
            }
            QLinearGradient tint(0,level-104,0,level+86);
            tint.setColorAt(0, color);
            tint.setColorAt(1, color.lighter(124));
            ridge << QPointF(Width,Height) << QPointF(0,Height);
            p.setBrush(tint);
            p.drawPolygon(ridge);
        }
    }

    void skyline() {
        for (int n=0; n<4; ++n) {
            const QColor shade(colors.land[n+1]);
            for (double x = -15; x < Width; ) {
                double w=random(22+n*8, 55+n*15);
                double top = shore-random(37, 223-34*n) - 66*std::abs(x-640)/640.;
                if (rng.bounded(9)==0) top -= 84;
                p.fillRect(QRectF(x,top,w,shore-top+1),shade);
                p.fillRect(QRectF(x+w*.16,top-9,w*.51,10),shade);
                if (rng.bounded(4)==0) {
                    p.fillRect(QRectF(x+w*.3,top-45,2,43),shade);
                    p.fillRect(QRectF(x+w*.3,top-46,2,3),QColor("#ff98ad"));
                }
                p.fillRect(QRectF(x,top,w*.14,shore-top),shade.lighter(123));
                for (double y=top+7; y<shore; y+=9) {
                    QColor light = rng.bounded(4)==0 ? "#64c4ec" : "#ffbc8f";
                    for (double a=x+6; a<x+w-5; a+=7)
                        if (rng.bounded(5)<2)
                            p.fillRect(QRectF(a,y,3,4),fade(light,rng.bounded(35,222)));
                }
                x+=w+random(-5,5);
            }
        }
    }

    void lake() {
        p.setRenderHint(QPainter::Antialiasing,false);
        const auto reflection = image.copy(0, 0, Width, shore);
        for (int y=shore; y<Height; ++y) {
            const double t = (y-shore)/double(Height-shore);
            const int v = shore-1-int(382*t+random(-13,13)*t);
            int dx = int(random(-21,21)*(t+.13));
            p.drawImage(dx, y, reflection, 0,v,Width,1);
            p.fillRect(0,y,Width,1,fade(colors.land[3],int(55+100*t)));
            p.fillRect(0,y,Width,1,fade(colors.horizon,int(60-45*t)));
            if (style != Aurora) {
                int w = int(random(8,153)*(1-t*.54));
                p.fillRect(int(sunX+random(-53,53))-w/2,y,w,1,fade(colors.sun,rng.bounded(15,159)));
            }
            for (int n=0;n<10;++n)
                p.fillRect(rng.bounded(Width),y,rng.bounded(15,128),1,fade(colors.horizon,rng.bounded(9,53)));
        }
        p.setRenderHint(QPainter::Antialiasing,true);
        if (style == City) return;
        QColor ink(colors.land[4]);
        for (int side : {-1,1}) {
            double reach=random(340,540);
            for (int i=0;i<reach;++i) {
                double x = side<0 ? i : Width-i;
                double t = (reach-i)/reach;
                double y = Height-139*t+9*sin(i*.026)+random(-3,4);
                p.fillRect(QRectF(x,y,2,Height-y),ink);
                if (i%10==0) pine(x,y+6,random(28,224)*t*t+14,ink);
            }
        }
    }

    void dunes() {
        for (int n=0; n<5; ++n) {
            double y = 290+76*n, a=random(0,6);
            QColor sand(colors.land[n]);
            QPainterPath crest;
            crest.moveTo(0,Height);
            for (int x=0; x<=Width; x+=2)
                crest.lineTo(x, y+72*sin(x*.004+a)+16*sin(x*.011+a));
            crest.lineTo(Width,Height);
            crest.closeSubpath();
            QLinearGradient g(0,y-76,0,y+115);
            g.setColorAt(0,sand.lighter(129));
            g.setColorAt(.21,sand);
            g.setColorAt(1,sand.darker(149));
            p.fillPath(crest,g);
            p.save();
            p.setClipPath(crest);
            for (int k=-1;k<=2;++k) {
                double x=(4.712389-a+6.283185*k)/.004;
                QPainterPath shade;
                shade.moveTo(x,y-111);
                shade.cubicTo(x-25,y+20,x+210,y+3,x+490,y+166);
                shade.lineTo(x+200,y+255);
                shade.lineTo(x-140,y);
                shade.closeSubpath();
                p.fillPath(shade,fade(colors.land[4],52));
            }
            p.restore();
        }
    }

    QImage run() {
        sky();
        if (style==Peaks || style==Dunes) birds();
        if (style==Dunes) dunes();
        else {
            if (style==City) skyline();
            else mountains();
            lake();
        }
        p.end();
        // Slight print grain breaks up banding on large, smooth gradients.
        auto *pixels = reinterpret_cast<QRgb *>(image.bits());
        quint32 state = rng.generate();
        for (int i=0; i<Width*Height; ++i) {
            state = state*1664525u+1013904223u;
            const int grain = int(state>>29)-3;
            QRgb c=pixels[i];
            pixels[i]=qRgb(qBound(0,qRed(c)+grain,255),qBound(0,qGreen(c)+grain,255),qBound(0,qBlue(c)+grain,255));
        }
        return image;
    }
};
}

QImage Scenes::render(int style, quint32 seed) {
    if (style<0 || style>=Count) return {};
    return Artist(style,seed).run();
}
