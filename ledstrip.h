#ifndef LEDSTRIP_H
#define LEDSTRIP_H

#include <QPoint>
#include <QColor>

/**
 * @brief LED 光源数据结构（同时兼容多点贴片 LED、市售固定规格灯丝与旧版自由灯棒）
 */
struct LEDStrip {
    QPoint start;               // 起点（点光源模式下 start == end）
    QPoint end;                 // 终点
    int radius = 150;           // 散射半径（像素）
    QColor color;               // 发光颜色
    bool isPoint = false;       // true=贴片点光源（0603/0805/2835），false=线形灯丝/灯棒
    int catalogColorId = -1;    // 0..5 市售现货色编号（-1=自由采样色）
    int filamentLengthMm = 0;   // 市售灯丝全长：26 / 38 / 53 mm（0=非固定规格灯丝）
    int smdPackage = 1;         // 贴片封装：0=0603, 1=0805, 2=2835（仅 isPoint 有效）
};

#endif // LEDSTRIP_H
