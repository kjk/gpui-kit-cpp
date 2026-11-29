// Chart data math: the helpers the painter and the hover overlay share. The
// data model itself lives in base/plot.h (gpui has no charts of its own).

#ifndef GPUI_UI_CHART_DATA_H_
#define GPUI_UI_CHART_DATA_H_

#include "base/plot.h"

namespace gpui {

void ChartValueDomain(const ChartSeries& c, float* outMin, float* outMax);
void ChartRadarDomain(const ChartSeries& c, float* outMin, float* outMax);
float ChartRadarFraction(float lo, float hi, float v);
Rgba ChartBarTooltipColor(const ChartSeries& c, int index);

} // namespace gpui

#endif // GPUI_UI_CHART_DATA_H_
