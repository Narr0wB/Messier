
#ifndef SEARCH_H 
#define SEARCH_H

#include <messier/movegen/position.hpp>
#include <messier/movegen/types.hpp>
#include <messier/movegen/move.hpp>
#include <messier/search/tt.hpp>
#include <messier/search/history.hpp>

#include <cmath>
#include <iostream>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <atomic>

namespace Search {
    struct SearchConfig {
        u64 search_start_time;
        u64 search_soft_time;
        u64 search_end_time;
        u64 nodeslimit;
        u32 movestogo;
        Move searchmove;
        int max_depth;
        int quiescence_depth;
        bool timeset;
        bool movetimeset;
        bool nodeset;
        bool infinite;
    };

    struct SearchInfo {
        u64 nodes;
        u64 qnodes;
        u64 reduced_nodes;
        u64 aw_iterations;
        u64 tt_hits;
        u64 generation;
        int completed_depth;
    };

    struct SearchStack {
        int  ply;
        int  qply;
        int  plies_from_null;
        int  static_eval;
        Move move;
        PieceType moved;
        Move bestmove;
        bool in_check;
        bool tt_hit;
        bool null_move;
    };

    struct SearchContext {
        QuietHistory quiet;
        CaptureHistory capture;
        KillerHistory killer;

        ContinuationHistory cont_one;
    };

    enum class WorkerState {
        IDLE = 0, SEARCHING, DEAD
    };

    class Worker {
        private:
            std::mutex m_mutex;
            std::condition_variable m_cv;
            std::atomic<bool> m_stop;
            std::atomic<bool> m_kill;

            WorkerState m_state;
            TTable& m_tt;

            Position m_root;

            u32 m_generation;
            SearchConfig m_cfg;
            SearchContext m_ctx;
            SearchInfo m_info;
            SearchStack m_ss[2 * MAX_PLY];

            std::array<Move, MAX_PLY> m_pv;

            std::thread m_thread;

            void idle_loop();
            void kill();

            void iterative_deepening(bool silent);
            bool exit_search();
            bool is_repetition(const Position& pos, const SearchStack* ss);

            template <Color C, bool PVnode> int quiescence(Position& pos, SearchStack *ss, int Aalpha, int Bbeta);
            template <Color C, bool PVnode> int search(Position& pos, SearchStack *ss, int Aalpha, int Bbeta, int depth);

        public:
            Worker(TTable& table) : 
                m_state(WorkerState::IDLE),
                m_stop(false),
                m_kill(false),
                m_generation(0),
                m_cfg(),
                m_ctx(),
                m_info(),
                m_tt(table),
                m_thread(&Worker::idle_loop, this)
            {}
            ~Worker() { kill(); }
		

            WorkerState get_state();
            void run(Position& pos, const SearchConfig& cfg);
            void bench(const SearchConfig& cfg);
            void clear();
            void stop();

            void prefetch_speculative(const Position& pos, Move m);
    };

    /* Utility functions */
    int extract_pv(const Position& root, const TTable& table, std::array<Move, MAX_PLY>& out);
    void compute_lmx_parameters();

    inline int mate_in(int ply) { return MATE_SCORE - ply; };
    inline int mated_in(int ply) { return -MATE_SCORE + ply; };
} // namespace Search

#endif // SEARCH_H
