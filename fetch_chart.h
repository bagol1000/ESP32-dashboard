#pragma once
#include "config.h"

void        fetch_chart_init();
FetchResult fetch_chart_data(const char* ticker, ChartData& out);
void        get_cached_chart(ChartData& out);
