#pragma once
#include "config.h"
#include "app_config.h"

// Market news: latest headlines from Finnhub (/api/v1/news), streamed object-by-object
// to keep peak RAM usage tiny. Cache is mutex-guarded: the data task writes, the UI task copies.

enum NewsState { NEWS_LOADING = 0, NEWS_OK, NEWS_FAILED };

void        fetch_news_init();
FetchResult fetch_market_news(const AppSettings& cfg);

// Copies the cached headlines (sorted newest-first). Returns false until the first successful fetch.
bool        get_cached_news(NewsItem* out, int max_items, int* out_count);
