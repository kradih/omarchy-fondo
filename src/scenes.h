#pragma once
#include <QImage>

namespace Scenes {
enum Style { Peaks, Aurora, Dunes, City, Count };
QImage render(int style, quint32 seed);
}
