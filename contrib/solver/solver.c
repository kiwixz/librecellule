#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <wasm_simd128.h>

#define EXPORT(name) __attribute__((export_name(name)))

enum {
  MAX_POSITIONS = 32000000,
  CHUNK_BITS = 12,
  CHUNK = 1 << CHUNK_BITS,
  MAX_CHUNKS = 1 << 13,
  ENTRY_BITS = 26,
  BUCKETS = 512,
  BOTTOM = 52,
  DEPOT = 53,
  FOUNDATION = 54,
};

enum { LOST, WINNABLE, CONTINUE, GAVE_UP };

#define NONE 0xffffffffu
#define ENTRY_MASK ((1u << ENTRY_BITS) - 1)

_Static_assert(MAX_CHUNKS * CHUNK <= 1 << (ENTRY_BITS - 1), "entry numbers and slot indexes must fit below the tag bits");

typedef union {
  uint8_t below[52];
  uint32_t w[13];
} Key;

typedef struct {
  Key keys[CHUNK];
  uint32_t hashes[CHUNK];
  uint32_t parents[CHUNK];
  uint64_t tops[CHUNK];
} Chunk;

typedef struct {
  Chunk *chunks[MAX_CHUNKS];
  uint32_t *slots;
  uint32_t slot_count;
  uint32_t size;
} Table;

typedef struct {
  uint32_t parent;
  uint8_t card;
  uint8_t below;
} Move;

typedef struct {
  Move *items;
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
static Key key;
static uint32_t zobrist[52 * 55];
static uint8_t column_of[52];
static uint8_t cards_above[52];
static unsigned column_count;
static unsigned depot_count;
static uint64_t depot_cards;
static uint64_t column_tops;
static unsigned needed[4];
static unsigned lengths[8];
static uint8_t tops[12];
static unsigned lowest_ranks[8];
static unsigned needed_counts[8];
static bool top_blocks[8];
static unsigned blockers;
static unsigned base_score;
static unsigned spaces;

static Table *winnable;
static Table *lost;
static Table *parents;
static Bucket queue[BUCKETS];
static uint32_t queued;
static unsigned lowest;
static unsigned sweep;
static uint32_t steps;
static uint32_t current;
static unsigned moved;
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
  return __builtin_memset(allocate(size), 0, size);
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

static uint64_t table_tops(const Table *t, uint32_t e) {
  return chunk_of(t, e)->tops[e & (CHUNK - 1)];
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
    uint32_t slot = t->slots[s];
    if (!slot)
      return NONE;
    if ((slot ^ h) & ~ENTRY_MASK)
      continue;

    uint32_t e = (slot & ENTRY_MASK) - 1;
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
  slots[s] = (h & ~ENTRY_MASK) | (e + 1);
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
  chunk->tops[e & (CHUNK - 1)] = column_tops;
  place(t->slots, t->slot_count, h, e);
  ++t->size;
  return e;
}

static void bucket_push(unsigned b, Move move) {
  if (b >= BUCKETS)
    __builtin_trap();
  Bucket *bucket = &queue[b];
  if (bucket->len == bucket->cap) {
    uint32_t cap = bucket->cap ? 2 * bucket->cap : 16;
    Move *items = allocate(sizeof(Move) * cap);
    for (uint32_t i = 0; i < bucket->len; ++i)
      items[i] = bucket->items[i];
    if (bucket->items)
      release(bucket->items, sizeof(Move) * bucket->cap);
    bucket->items = items;
    bucket->cap = cap;
  }
  bucket->items[bucket->len++] = move;
  ++queued;
  if (b < lowest)
    lowest = b;
}

static uint32_t hash_key(void) {
  uint32_t h = 0;
  for (unsigned i = 0; i < 52; ++i)
    h ^= zobrist[55 * i + key.below[i]];
  return h;
}

static uint64_t cards_on(unsigned place) {
  static const unsigned starts[4] = {0, 16, 32, 36};
  uint64_t r = 0;
  for (unsigned i = 0; i < 4; ++i) {
    v128_t equal = wasm_i8x16_eq(wasm_v128_load(key.below + starts[i]), wasm_i8x16_splat(place));
    r |= (uint64_t)wasm_i8x16_bitmask(equal) << starts[i];
  }
  return r;
}

static void layout(void) {
  depot_cards = cards_on(DEPOT);
  uint64_t done = cards_on(FOUNDATION);
  for (unsigned s = 0; s < 4; ++s)
    needed[s] = __builtin_ctzll((~done & 0x1111111111111 << s) | 1ull << (52 + s)) / 4;

  column_count = 0;
  blockers = 0;
  for (uint64_t m = column_tops; m; m &= m - 1) {
    unsigned c = column_count++;
    unsigned length = 0;
    uint64_t sorted = 0;
    tops[c] = __builtin_ctzll(m);
    for (unsigned card = tops[c]; card != BOTTOM; card = key.below[card]) {
      sorted = (sorted & ((16ull << (card & ~3)) - 1)) | 1ull << card;
      column_of[card] = c;
      cards_above[card] = length++;
    }
    blockers += length - __builtin_popcountll(sorted);
    lengths[c] = length;
    lowest_ranks[c] = rank(__builtin_ctzll(sorted));
    needed_counts[c] = 0;
    top_blocks[c] = !(sorted >> tops[c] & 1);
  }

  depot_count = 0;
  for (uint64_t m = depot_cards; m; m &= m - 1)
    tops[column_count + depot_count++] = __builtin_ctzll(m);

  spaces = 12 - column_count - depot_count;
  base_score = column_count + 52 - needed[0] - needed[1] - needed[2] - needed[3];
  for (unsigned s = 0; s < 4; ++s) {
    unsigned card = needed[s] * 4 + s;
    if (needed[s] < 13 && key.below[card] <= BOTTOM) {
      ++needed_counts[column_of[card]];
      base_score += cards_above[card];
    }
  }
}

static bool is_safe(unsigned card) {
  unsigned s = suit(card);
  unsigned other = needed[s ^ 1] < needed[s ^ 2] ? needed[s ^ 1] : needed[s ^ 2];
  return other >= rank(card) || (other + 1 >= rank(card) && needed[s ^ 3] + 2 >= rank(card));
}

static unsigned score(unsigned card, unsigned from, unsigned below) {
  unsigned b = blockers;
  unsigned r = base_score;
  unsigned free = spaces + (from >= column_count || lengths[from] == 1) - (below == BOTTOM || below == DEPOT);
  if (from < column_count) {
    b -= top_blocks[from];
    r -= needed_counts[from] - (rank(card) == needed[suit(card)]);
    if (lengths[from] == 1)
      --r;
  }

  if (below < BOTTOM) {
    b += rank(card) > lowest_ranks[column_of[below]];
    r += needed_counts[column_of[below]];
  }
  else if (below == BOTTOM)
    ++r;
  else if (below == FOUNDATION) {
    --r;
    if (rank(card) < 12 && key.below[card + 4] <= BOTTOM)
      r += cards_above[card + 4] - (column_of[card + 4] == from);
  }

  return b > free ? r + 6 * b : 0;
}

static void clear_queue(void) {
  for (unsigned b = 0; b < BUCKETS; ++b)
    queue[b].len = 0;
  queued = 0;
  lowest = 0;
  sweep = 0;
  steps = 0;
}

static uint32_t hash_after(uint32_t h, unsigned card, unsigned below) {
  return h ^ zobrist[55 * card + key.below[card]] ^ zobrist[55 * card + below];
}

static bool try_move(unsigned card, unsigned from, unsigned below, uint32_t h) {
  unsigned cost = score(card, from, below);

  uint32_t next = hash_after(h, card, below);
  unsigned original = key.below[card];
  key.below[card] = below;
  bool known_lost = lost->size && table_find(lost, next) != NONE;
  bool known = winnable->size && table_find(winnable, next) != NONE;
  key.below[card] = original;

  if (known_lost) {
    lost_used = true;
    return false;
  }

  if (cost > 0 && !known) {
    bucket_push(cost, (Move){current, card, below});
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

  for (uint32_t e = current; e != NONE; e = table_parent(parents, e)) {
    key = *table_key(parents, e);
    uint32_t eh = table_hash(parents, e);
    if (table_find(winnable, eh) == NONE)
      table_add(winnable, eh, NONE);
  }
  return true;
}

static uint64_t parents_of(unsigned card) {
  return (color(suit(card)) ? 9ull : 6ull) << (rank(card) + 1) * 4;
}

static bool expand(uint32_t h) {
  for (unsigned s = 0; s < 4; ++s) {
    unsigned card = needed[s] * 4 + s;
    if ((column_tops | depot_cards) >> card & 1 && is_safe(card))
      return try_move(card, depot_cards >> card & 1 ? column_count : column_of[card], FOUNDATION, h);
  }

  for (unsigned from = 0; from < column_count + depot_count; ++from) {
    unsigned card = tops[from];
    if (card == moved)
      continue;

    if (rank(card) == needed[suit(card)] && try_move(card, from, FOUNDATION, h))
      return true;

    if (column_count < 8 && (from >= column_count || lengths[from] > 1) && try_move(card, from, BOTTOM, h))
      return true;

    for (uint64_t m = column_tops & parents_of(card); m; m &= m - 1) {
      if (try_move(card, from, __builtin_ctzll(m), h))
        return true;
    }

    if (from < column_count && depot_count < 4 && try_move(card, from, DEPOT, h))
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

EXPORT("forget") void forget(void) {
  heap_top = 0;
  for (unsigned i = 0; i < 32; ++i)
    free_lists[i] = (FreeList){0, NULL};
  for (unsigned b = 0; b < BUCKETS; ++b)
    queue[b] = (Bucket){NULL, 0, 0};
  winnable = lost = parents = NULL;
}

EXPORT("start_key") Key *get_start_key(void) {
  return &start_key;
}

EXPORT("start") int start(void) {
  ensure_memory();
  end_search();

  key = start_key;
  uint32_t h = hash_key();
  column_tops = 0;
  for (unsigned i = 0; i < 52; ++i)
    column_tops |= (uint64_t)(key.below[i] <= BOTTOM) << i;
  for (unsigned i = 0; i < 52; ++i) {
    if (key.below[i] < BOTTOM)
      column_tops &= ~(1ull << key.below[i]);
  }
  layout();
  if (table_find(winnable, h) != NONE || blockers <= spaces)
    return WINNABLE;
  if (table_find(lost, h) != NONE)
    return LOST;

  parents = table_create();
  lost_used = false;
  current = table_add(parents, h, NONE);
  moved = NONE;
  if (expand(h)) {
    end_search();
    return WINNABLE;
  }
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

    if (parents->size + queued > MAX_POSITIONS) {
      end_search();
      return GAVE_UP;
    }

    if (budget-- <= 0)
      return CONTINUE;

    unsigned b = lowest;
    if (++steps % 2 == 0) {
      do
        sweep = sweep < lowest + steps / 64 && sweep < BUCKETS - 1 ? sweep + 1 : lowest;
      while (!queue[sweep].len);
      b = sweep;
    }
    Bucket *bucket = &queue[b];
    Move move = bucket->items[--bucket->len];
    --queued;
    key = *table_key(parents, move.parent);
    unsigned original = key.below[move.card];
    uint32_t h = hash_after(table_hash(parents, move.parent), move.card, move.below);
    key.below[move.card] = move.below;
    if (table_find(parents, h) != NONE)
      continue;

    column_tops = table_tops(parents, move.parent) & ~(1ull << move.card);
    if (original < BOTTOM)
      column_tops |= 1ull << original;
    if (move.below < BOTTOM)
      column_tops &= ~(1ull << move.below);
    if (move.below <= BOTTOM)
      column_tops |= 1ull << move.card;
    current = table_add(parents, h, move.parent);
    moved = move.card;
    layout();
    if (expand(h)) {
      end_search();
      return WINNABLE;
    }
  }
}
