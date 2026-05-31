#pragma once
#include "config.h"

void        data_manager_init();
FetchResult fetch_crypto(const char* api_symbol, const char* display_symbol, AssetData& out);
FetchResult fetch_stock(const char* symbol, AssetData& out);
