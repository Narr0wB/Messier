
#ifndef TRANSPOSITION_H
#define TRANSPOSITION_H

#include <tuple>

#include <messier/movegen/move.hpp>
#include <messier/log.hpp>
#include <messier/misc.hpp>

#define FLAG_EMPTY 0
#define FLAG_EXACT 1
#define FLAG_ALPHA 2
#define FLAG_BETA 3

#define MATE_SCORE (INT16_MAX / 2)
#define INFTY      (MATE_SCORE + 10) 
#define NO_SCORE   (INFTY + 1)

#define GENERATION_MASK 0b111111
#define HASH_MASK       0xFFFFFFFF
#define CLUSTER_SIZE    5

struct Transposition {
    u32 hash;
    i16 score;
    i16 eval;
    Move move;
    i8 depth;
    u8 flags : 2;
    u8 generation : 6;

    Transposition() = default;

    Transposition(u8 f, u64 h, i8 d, int sc, int e, Move m, u8 gen) : 
    flags(f), hash(h & HASH_MASK), depth(d), score(sc), move(m), eval(e), generation(gen) {};
};

struct alignas(64) Cluster : std::array<Transposition, CLUSTER_SIZE> {};

// #define NO_HASH_ENTRY { FLAG_EMPTY, 0, 0, NO_SCORE, NO_SCORE, Move::none(), 0 }
#define DEFAULT_CAPACITY (1ULL << 20)
#define MAX_CAPACITY (1ULL << 25)

class TTable {
    private:

        std::vector<Cluster> m_map;
        size_t m_capacity;
        size_t m_stored;

    public:
        TTable(size_t capacity) :
            m_capacity(capacity),
            m_stored(0)
        {
            if (capacity > MAX_CAPACITY)
                m_capacity = MAX_CAPACITY;

            m_map.resize(m_capacity);
        }

        TTable() : m_capacity(DEFAULT_CAPACITY), m_stored(0) { m_map.resize(m_capacity); };

        inline size_t stored() const { return m_stored; }
        inline size_t capacity() const { return m_capacity; }

        inline void resize(size_t new_capacity) { m_map.resize(new_capacity); m_capacity = new_capacity; }
        inline void clear();

        inline void push(u64 hash, const Transposition& t);
        inline std::tuple<bool, const Transposition*> probe(u64 hash) const;

        inline void prefetch(u64 hash) const { __builtin_prefetch((const void*)&m_map[mul_hi64(hash, m_map.size())], 0, 3); };
};

inline void TTable::push(u64 hash, const Transposition& t)
{
    Cluster& c = m_map[mul_hi64(hash, m_map.size())];

    int candidate = -1;
    int age       = -1;
    int depth     = INT32_MAX;

    for (int i = 0; i < CLUSTER_SIZE; ++i) {
        if (c[i].flags == FLAG_EMPTY) {
            candidate = i;
            m_stored++;
            break;
        }

        if (c[i].hash == t.hash) {
            if (t.depth >= c[i].depth)
                c[i] = t;
            else
                c[i].generation = t.generation;

            return;
        }

        const u8 entry_age = (t.generation + 64U - c[i].generation) & GENERATION_MASK;

        if (entry_age > age || (entry_age == age && c[i].depth < depth)) {
            candidate = i;
            age       = entry_age;
            depth     = c[i].depth;
        }
    }

    if (candidate >= 0)
        c[candidate] = t;
}

inline std::tuple<bool, const Transposition*> TTable::probe(u64 hash) const
{
    const Cluster& c = m_map[mul_hi64(hash, m_map.size())];

    for (int i = 0; i < CLUSTER_SIZE; ++i)
        if (c[i].flags != FLAG_EMPTY && c[i].hash == (hash & HASH_MASK))
            return {true, &c[i]};

    return {false, nullptr};
}

inline void TTable::clear()
{
    m_map.clear();
    m_map.resize(m_capacity);
    m_stored = 0;
}

#endif
