#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define EXPORT(name) __attribute__((export_name(name)))

enum {
  MAX_COLUMN = 19,
  MAX_POSITIONS = 10000000,
  CHUNK_BITS = 12,
  CHUNK = 1 << CHUNK_BITS,
  MAX_CHUNKS = 1 << 13,
  BUCKETS = 512,
  BOTTOM = 52,
  DEPOT = 53,
  FOUNDATION = 54,
};

enum { LOST, WINNABLE, CONTINUE, GAVE_UP };

#define NONE 0xffffffffu

typedef struct {
  uint8_t cols[8][MAX_COLUMN];
  uint8_t lens[8];
  uint8_t depots[4];
  uint8_t depot_count;
} Position;

typedef union {
  uint8_t below[52];
  uint32_t w[13];
} Key;

typedef struct {
  Key keys[CHUNK];
  uint32_t hashes[CHUNK];
  uint32_t parents[CHUNK];
} Chunk;

typedef struct {
  Chunk *chunks[MAX_CHUNKS];
  uint32_t *slots;
  uint32_t slot_count;
  uint32_t size;
} Table;

typedef struct {
  uint32_t *items;
  uint32_t len;
  uint32_t cap;
} Bucket;

typedef struct {
  uint32_t size;
  void *head;
} FreeList;

extern unsigned char __heap_base;

static uintptr_t heap_top;
static FreeList free_lists[32];

static Key start_key;
static Position p;
static Key key;
static uint32_t zobrist[52 * 55];
static int8_t above[52];
static uint8_t column_of[52];
static uint8_t bottoms[8];
static unsigned needed[4];

static Table *winnable;
static Table *lost;
static Table *parents;
static Bucket queue[BUCKETS];
static unsigned lowest;
static uint32_t current;
static bool lost_used;

static FreeList *free_list(uint32_t size) {
  for (unsigned i = 0; i < 32; ++i) {
    if (free_lists[i].size == size || !free_lists[i].size) {
      free_lists[i].size = size;
      return &free_lists[i];
    }
  }
  __builtin_trap();
}

static void *allocate(uint32_t size) {
  size = (size + 15) & ~15u;
  FreeList *list = free_list(size);
  if (list->head) {
    void *r = list->head;
    list->head = *(void **)r;
    return r;
  }

  if (!heap_top)
    heap_top = ((uintptr_t)&__heap_base + 15) & ~(uintptr_t)15;
  if (heap_top > UINTPTR_MAX - size)
    __builtin_trap();
  uintptr_t r = heap_top;
  heap_top += size;

  size_t pages = (heap_top + 65535) >> 16;
  size_t have = __builtin_wasm_memory_size(0);
  if (pages > have && __builtin_wasm_memory_grow(0, pages - have) == (size_t)-1)
    __builtin_trap();
  return (void *)r;
}

static void release(void *block, uint32_t size) {
  FreeList *list = free_list((size + 15) & ~15u);
  *(void **)block = list->head;
  list->head = block;
}

static void *allocate_zeroed(uint32_t size) {
  uint32_t *r = allocate(size);
  for (uint32_t i = 0; i < size / 4; ++i)
    r[i] = 0;
  return r;
}

static unsigned rank(unsigned card) {
  return card >> 2;
}

static unsigned suit(unsigned card) {
  return card & 3;
}

static unsigned color(unsigned s) {
  return s == 1 || s == 2;
}

static Table *table_create(void) {
  Table *t = allocate(sizeof(Table));
  t->size = 0;
  t->slot_count = 2 * CHUNK;
  t->slots = allocate_zeroed(4 * t->slot_count);
  return t;
}

static void table_free(Table *t) {
  if (!t)
    return;
  for (uint32_t c = 0; c << CHUNK_BITS < t->size; ++c)
    release(t->chunks[c], sizeof(Chunk));
  release(t->slots, 4 * t->slot_count);
  release(t, sizeof(Table));
}

static Chunk *chunk_of(const Table *t, uint32_t e) {
  return t->chunks[e >> CHUNK_BITS];
}

static uint32_t table_hash(const Table *t, uint32_t e) {
  return chunk_of(t, e)->hashes[e & (CHUNK - 1)];
}

static uint32_t table_parent(const Table *t, uint32_t e) {
  return chunk_of(t, e)->parents[e & (CHUNK - 1)];
}

static Key *table_key(const Table *t, uint32_t e) {
  return &chunk_of(t, e)->keys[e & (CHUNK - 1)];
}

static uint32_t table_find(const Table *t, uint32_t h) {
  uint32_t mask = t->slot_count - 1;
  for (uint32_t s = h & mask;; s = (s + 1) & mask) {
    uint32_t e = t->slots[s];
    if (!e)
      return NONE;
    --e;
    if (table_hash(t, e) != h)
      continue;

    const Key *k = table_key(t, e);
    bool equal = true;
    for (int i = 0; i < 13; ++i)
      equal &= k->w[i] == key.w[i];
    if (equal)
      return e;
  }
}

static void place(uint32_t *slots, uint32_t slot_count, uint32_t h, uint32_t e) {
  uint32_t mask = slot_count - 1;
  uint32_t s = h & mask;
  while (slots[s])
    s = (s + 1) & mask;
  slots[s] = e + 1;
}

static uint32_t table_add(Table *t, uint32_t h, uint32_t parent) {
  uint32_t e = t->size;
  if (!(e & (CHUNK - 1))) {
    if (e >> CHUNK_BITS == MAX_CHUNKS)
      __builtin_trap();
    t->chunks[e >> CHUNK_BITS] = allocate(sizeof(Chunk));
  }

  if (2 * (e + 1) > t->slot_count) {
    uint32_t slot_count = 2 * t->slot_count;
    uint32_t *slots = allocate_zeroed(4 * slot_count);
    for (uint32_t i = 0; i < e; ++i)
      place(slots, slot_count, table_hash(t, i), i);
    release(t->slots, 4 * t->slot_count);
    t->slots = slots;
    t->slot_count = slot_count;
  }

  Chunk *chunk = chunk_of(t, e);
  chunk->keys[e & (CHUNK - 1)] = key;
  chunk->hashes[e & (CHUNK - 1)] = h;
  chunk->parents[e & (CHUNK - 1)] = parent;
  place(t->slots, t->slot_count, h, e);
  ++t->size;
  return e;
}

static void bucket_push(unsigned b, uint32_t entry) {
  if (b >= BUCKETS)
    __builtin_trap();
  Bucket *bucket = &queue[b];
  if (bucket->len == bucket->cap) {
    uint32_t cap = bucket->cap ? 2 * bucket->cap : 16;
    uint32_t *items = allocate(4 * cap);
    for (uint32_t i = 0; i < bucket->len; ++i)
      items[i] = bucket->items[i];
    if (bucket->items)
      release(bucket->items, 4 * bucket->cap);
    bucket->items = items;
    bucket->cap = cap;
  }
  bucket->items[bucket->len++] = entry;
  if (b < lowest)
    lowest = b;
}

static void push(Position *pos, unsigned c, unsigned card) {
  pos->cols[c][pos->lens[c]++] = card;
}

static void pop(Position *pos, unsigned c) {
  --pos->lens[c];
}

static unsigned add_depot(Position *pos, unsigned card) {
  unsigned d = pos->depot_count++;
  for (; d > 0 && pos->depots[d - 1] > card; --d)
    pos->depots[d] = pos->depots[d - 1];
  pos->depots[d] = card;
  return d;
}

static void remove_depot(Position *pos, unsigned d) {
  unsigned count = --pos->depot_count;
  for (; d < count; ++d)
    pos->depots[d] = pos->depots[d + 1];
}

static unsigned top(const Position *pos, unsigned from) {
  return from < 8 ? pos->cols[from][pos->lens[from] - 1] : pos->depots[from - 8];
}

static void take(Position *pos, unsigned from) {
  if (from < 8)
    pop(pos, from);
  else
    remove_depot(pos, from - 8);
}

static void put_back(Position *pos, unsigned from, unsigned card) {
  if (from < 8)
    push(pos, from, card);
  else
    add_depot(pos, card);
}

static uint32_t hash_key(void) {
  uint32_t h = 0;
  for (unsigned i = 0; i < 52; ++i)
    h ^= zobrist[55 * i + key.below[i]];
  return h;
}

static void layout(Position *pos) {
  unsigned column_count = 0;
  unsigned depot_count = 0;
  needed[0] = needed[1] = needed[2] = needed[3] = 0;
  for (unsigned i = 0; i < 52; ++i)
    above[i] = -1;
  for (unsigned i = 0; i < 52; ++i) {
    unsigned below = key.below[i];
    if (below < BOTTOM)
      above[below] = i;
    else if (below == BOTTOM)
      bottoms[column_count++] = i;
    else if (below == DEPOT)
      pos->depots[depot_count++] = i;
    else
      ++needed[i & 3];
  }

  pos->depot_count = depot_count;

  for (unsigned c = 0; c < 8; ++c) {
    unsigned length = 0;
    if (c >= 8 - column_count) {
      for (int card = bottoms[c - 8 + column_count]; card >= 0; card = above[card]) {
        pos->cols[c][length++] = card;
        column_of[card] = c;
      }
    }
    pos->lens[c] = length;
  }
}

static bool is_safe(unsigned card) {
  if (rank(card) != needed[suit(card)])
    return false;
  for (unsigned s = 0; s < 4; ++s) {
    if (color(s) != color(suit(card)) && needed[s] < rank(card))
      return false;
  }
  return true;
}

static unsigned score(const Position *pos) {
  unsigned blockers = 0;
  unsigned r = 2 * pos->depot_count;

  for (unsigned c = 0; c < 8; ++c) {
    unsigned length = pos->lens[c];
    if (length)
      r += 2;

    unsigned lowest_rank = 13;
    for (unsigned i = 0; i < length; ++i) {
      unsigned card = pos->cols[c][i];
      if (rank(card) > lowest_rank)
        ++blockers;
      else
        lowest_rank = rank(card);

      if (rank(card) == needed[suit(card)])
        r += length - 1 - i;
    }
  }

  return blockers ? r + 4 * blockers : 0;
}

static void clear_queue(void) {
  for (unsigned b = 0; b < BUCKETS; ++b)
    queue[b].len = 0;
  lowest = 0;
}

static bool consider(uint32_t h) {
  if (table_find(parents, h) != NONE)
    return false;

  if (table_find(lost, h) != NONE) {
    lost_used = true;
    return false;
  }

  uint32_t next = table_add(parents, h, current);

  unsigned cost = score(&p);
  bool known = table_find(winnable, h) != NONE;
  if (cost > 0 && !known) {
    bucket_push(cost, next);
    return false;
  }

  if (!known) {
    table_free(winnable);
    winnable = table_create();
    if (!lost_used) {
      table_free(lost);
      lost = table_create();
    }
  }

  for (uint32_t e = next; e != NONE; e = table_parent(parents, e)) {
    key = *table_key(parents, e);
    uint32_t eh = table_hash(parents, e);
    if (table_find(winnable, eh) == NONE)
      table_add(winnable, eh, NONE);
  }
  return true;
}

static bool try_move(unsigned card, unsigned below, uint32_t h) {
  unsigned original = key.below[card];
  key.below[card] = below;
  bool r = consider(h ^ zobrist[55 * card + original] ^ zobrist[55 * card + below]);
  key.below[card] = original;
  return r;
}

static bool try_foundation(unsigned card, uint32_t h) {
  ++needed[suit(card)];
  bool r = try_move(card, FOUNDATION, h);
  --needed[suit(card)];
  return r;
}

static bool is_target(int target, unsigned from) {
  return key.below[target] <= BOTTOM && above[target] < 0 && column_of[target] != from;
}

static bool try_column(unsigned card, unsigned target, uint32_t h) {
  push(&p, column_of[target], card);
  bool r = try_move(card, target, h);
  pop(&p, column_of[target]);
  return r;
}

static bool expand(uint32_t h) {
  int empty_column = p.lens[0] ? -1 : 0;
  unsigned count = p.depot_count;

  for (unsigned from = 0; from < 8 + count; ++from) {
    if (from < 8 && !p.lens[from])
      continue;

    unsigned card = top(&p, from);
    if (!is_safe(card))
      continue;

    take(&p, from);
    bool r = try_foundation(card, h);
    put_back(&p, from, card);
    return r;
  }

  for (unsigned from = 0; from < 8 + count; ++from) {
    int from_length = from < 8 ? p.lens[from] : -1;
    if (!from_length)
      continue;

    unsigned card = top(&p, from);
    take(&p, from);

    bool r = rank(card) == needed[suit(card)] && try_foundation(card, h);

    if (!r && empty_column == 0 && from_length != 1) {
      push(&p, 0, card);
      r = try_move(card, BOTTOM, h);
      pop(&p, 0);
    }

    if (rank(card) < 12) {
      unsigned next = (rank(card) + 1) * 4;
      int first = color(suit(card)) ? next : next + 1;
      int second = color(suit(card)) ? next + 3 : next + 2;
      if (!is_target(second, from))
        second = -1;
      if (!is_target(first, from)) {
        first = second;
        second = -1;
      }
      if (second >= 0 && column_of[second] < column_of[first]) {
        int t = first;
        first = second;
        second = t;
      }

      if (!r && first >= 0)
        r = try_column(card, first, h);
      if (!r && second >= 0)
        r = try_column(card, second, h);
    }

    if (!r && from < 8 && count < 4) {
      unsigned d = add_depot(&p, card);
      r = try_move(card, DEPOT, h);
      remove_depot(&p, d);
    }

    put_back(&p, from, card);
    if (r)
      return true;
  }

  return false;
}

static void end_search(void) {
  table_free(parents);
  parents = NULL;
  clear_queue();
}

static void ensure_memory(void) {
  if (winnable)
    return;
  uint32_t x = 0x9e3779b9;
  for (unsigned i = 0; i < 52 * 55; ++i) {
    x += 0x9e3779b9;
    uint32_t z = x;
    z = (z ^ z >> 16) * 0x85ebca6bu;
    z = (z ^ z >> 13) * 0xc2b2ae35u;
    zobrist[i] = z ^ z >> 16;
  }
  winnable = table_create();
  lost = table_create();
}

EXPORT("start_key") Key *get_start_key(void) {
  return &start_key;
}

EXPORT("start") int start(void) {
  ensure_memory();
  end_search();

  key = start_key;
  uint32_t h = hash_key();
  layout(&p);
  if (table_find(winnable, h) != NONE || score(&p) == 0)
    return WINNABLE;
  if (table_find(lost, h) != NONE)
    return LOST;

  parents = table_create();
  lost_used = false;
  bucket_push(0, table_add(parents, h, NONE));
  return CONTINUE;
}

EXPORT("step") int step(int budget) {
  for (;;) {
    while (lowest < BUCKETS && !queue[lowest].len)
      ++lowest;

    if (lowest == BUCKETS) {
      if (!lost_used) {
        table_free(lost);
        lost = parents;
      }
      else {
        for (uint32_t e = 0; e < parents->size; ++e) {
          key = *table_key(parents, e);
          table_add(lost, table_hash(parents, e), NONE);
        }
        table_free(parents);
      }
      parents = NULL;
      clear_queue();
      return LOST;
    }

    if (parents->size > MAX_POSITIONS) {
      end_search();
      return GAVE_UP;
    }

    if (budget-- <= 0)
      return CONTINUE;

    current = queue[lowest].items[--queue[lowest].len];
    key = *table_key(parents, current);
    layout(&p);

    if (expand(table_hash(parents, current))) {
      end_search();
      return WINNABLE;
    }
  }
}
