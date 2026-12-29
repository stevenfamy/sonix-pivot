#ifndef GUI_TILEORDER_H
#define GUI_TILEORDER_H

#include "src/gui/shell/gridpage.h"

#define TILE_ORDER_MAX 20
#define HOME_TILE_LIMIT 4

typedef enum {
	TILE_HIDDEN,
	TILE_VISIBLE,
	TILE_HOME,
	TILE_STREAMING,
	TILE_GROUP_COUNT,
} tile_group_t;

typedef struct {
	const char *id;
	grid_entry_t entry;
	bool initially_hidden;
	bool initially_streaming;
} tile_choice_t;

typedef struct {
	const char *section;
	const tile_choice_t *choices;
	int count;
	const char *default_home;
	bool has_streaming; // whether TILE_STREAMING is one of its groups
	void (*changed)(void);
	int items[TILE_GROUP_COUNT][TILE_ORDER_MAX];
	int lengths[TILE_GROUP_COUNT];
	bool loaded;
} tile_order_t;

int tile_order_count(tile_order_t *order, tile_group_t group);
int tile_order_at(tile_order_t *order, tile_group_t group, int position);
bool tile_order_move(tile_order_t *order, int tile, tile_group_t group, int position);

// Moves the tile `id` from Home to `position` among the others, for an order
// saved when it stood there by default. Once: back on Home by hand, it stays.
void tile_order_leave_home_once(tile_order_t *order, const char *id, int position);

#endif
