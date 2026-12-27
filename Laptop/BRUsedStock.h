#pragma once

// A missing maximum keeps older INIs on the per-item supply system.
struct BRUsedStockSettings
{
	int days = 1;
	int swaps = 0;
	int minItems = 0;
	int maxItems = -1;
	int minLevels = 1;
	int maxLevels = 2;
	int minTotal = 0;
	int maxTotal = -1;
};

extern BRUsedStockSettings brUsedStock;
int BRUsedLevelsAhead(unsigned short item);
