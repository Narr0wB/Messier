# Messier audit

Audited at commit `daaf30f` on 2026-11-02. No source files were changed; all tests ran on a separate copy of the code.

**Move generation is solid, but the search and UCI layers have real bugs.** Three can cost games or crash the engine: illegal `bestmove 0000` replies, wrong 50-move scores, and crashes on commands sent mid-search. There is also an easy speedup of about 16% with identical search results.

## Bugs reproduced by running the engine

| # | Severity | Location | Problem | Evidence |
|---|---|---|---|---|
| 1 | High | `src/search/search.cpp:697` | If the search stops before depth 1 completes, the engine plays `bestmove 0000`, which forfeits a real game. | `go movetime 0`, `go wtime 1 btime 1`, and `go infinite` followed at once by `stop` |
| 2 | High | `src/search/search.cpp:569`, `:274` | The 50-move check runs after the subtree search, so TT cuts and fail-highs return before it. | `8/8/3k4/8/8/3K4/8/R7 w - - 90 80` scores +603 at depths 10-14, though a separate solver found no mate within 10 moves, so it should be a draw. There were 3,785 TT cuts at halfmove 100 or above. |
| 3 | High | `src/engine.cpp:199`, `:216`, `src/search/search.cpp:58` | `setoption name Hash` and `ucinewgame` change the TT while the worker is searching. | Crashed with SIGTRAP in 5 of 5 runs each; 3 of 3 control runs without a mid-search command exited cleanly. |
| 4 | Medium | `src/search/search.cpp:411` | `searchmoves` compares raw moves including flags, but `from_string` does not set capture, castling or double-push flags. Only the first listed move is used (`src/engine.cpp:306`). | `e5f7`, `e1g1` and `a2a4` each gave 0 nodes and `bestmove 0000` on Kiwipete. |
| 5 | Medium | `src/engine.cpp:114`, `:249` | A negative clock is rejected with no reply, so a GUI would wait forever. The `time < 0` handling at `:41` can never run. | `go wtime -5 btime 1000` gave no `bestmove`. |
| 6 | Medium | `src/engine.cpp:127` | A FEN without move counters is silently ignored, so the engine searches the old board. | A KRK FEN without counters produced `d2d4` from the start position. |
| 7 | Low | `include/messier/movegen/position.hpp:95` | The `UndoInfo` "copy" constructor resets `epsq`, and `extract_pv` copies the position this way (`src/search/search.cpp:704`). | PV length was 0 with a capturable en passant at the root and 10 without it. `bestmove` is unaffected. |

### Notes on bug 2

A trial patch moved the check to the top of the node and blocked TT cuts at halfmove 90 or above. The +600 scores went away and bench node counts did not change. It is not ready to use, though: that position reached only depth 11 in 4 seconds instead of 18, and scores were still +82 and +56 rather than 0.

## Search logic issues from code review

| Severity | Location | Problem | How often / when |
|---|---|---|---|
| Medium | `include/messier/movegen/position.hpp:766` | Null moves do not reset the repetition window, so "repetitions" can span a null move. | 36 of 1,150 repetition hits at bench 17 |
| Medium | `src/movegen/position.cpp:195`, `include/messier/movegen/position.hpp:1259` | TT move validation is weak: non-pawn flags are not checked, and `is_legal` does not confirm a move answers a check. | Needs a 32-bit key collision, but a bad move could corrupt the board |
| Low | `src/search/search.cpp:348` | Razoring is off by one: with window `(alpha-1, alpha)`, a score equal to alpha is a fail-high but is treated as a fail-low. Use `(alpha, alpha+1)`. | 735 of 206,506 razor returns |
| Low | `src/search/search.cpp:502` | Fail-low nodes replace the TT move with an unreliable "best" move. | 53,375 of 116,754 fail-low nodes that had a TT move |
| Low | `src/search/search.cpp:394` | `improving` is always false if the position two plies back was in check. | Not measured |
| Low | `src/search/search.cpp:71` | `kill()` sets its flag and notifies without the mutex, so a lost wakeup could hang shutdown. | Not reproduced |
| Low | `include/messier/movegen/position.hpp:29` | The 1024-entry history array has no bounds guard. | Very long games only |
| Low | `src/engine.cpp:354` | The debug `probe` command reads `entry` before checking `hit`. | Did not crash in testing |

**Suspected but not reproduced:** pruning has no guard for mate scores (`src/search/search.cpp:428-456`), which could produce false mates. All 203 distinct mate claims from 60 self-play games were correct, so treat a guard as hardening rather than an urgent fix.

## Hot-path performance

Self-time from a sampling profile during `bench 20`, excluding the idle thread:

| Function | Self time |
|---|---|
| `evaluate` | 26.8% |
| `quiescence` | 21.1% |
| `MovePicker::next` | 17.9% |
| `search` | 13.3% |
| `gives_check` | 9.5% |
| `see` | 5.9% |

Each change was measured separately at bench 17. All variants searched exactly 7,468,097 nodes, so the search itself did not change. Baseline varied from 3.06M to 3.21M nodes per second, so gains of 2-3% are within noise.

| Change | Speedup |
|---|---|
| Make `Move` and `ExtMove` trivial, so move arrays are not zeroed at every node (`include/messier/movegen/types.hpp:195`, `include/messier/search/movepicker.hpp:53`) | **about 16-18%** |
| Compute pawn attacks in bulk in `evaluate` | about 4.5% |
| Replace the `memcpy`-based `gives_check` with a direct check (verified by perft) | about 2% (noise) |
| Build with `b_ndebug=true`; release builds currently keep asserts and libc++ hardening | about 2% (noise) |
| Cache pins in SEE | none |
| `Move` change, `gives_check`, `b_ndebug` and SEE caching combined | about 19% |

### Worth trying, not measured

- Share the danger and pin calculations between the capture and quiet generation passes (`include/messier/movegen/position.hpp:810-872`).
- Update material and piece-square scores incrementally, and cache pawn shelter in a hash.
- Avoid scanning every pawn in `play_null_move` (`include/messier/movegen/position.hpp:770`).
- Stop computing `in_check` twice when search drops into quiescence (`src/search/search.cpp:293`, `:188`).
- Use 64-byte aligned TT clusters with prefetch. Clusters are 48 bytes today, and this change would alter search results.

## Strength ideas to test

None of these have been Elo-tested, so run each through `bench/selfplay.py` with SPRT:

1. **Time management:** there is only a hard limit, and partial iterations are thrown away. Add a soft limit and use the best move from a partial iteration.
2. **Check extensions:** there are none today. Adding them also requires a ply guard in `search`, which does not have one.
3. **Depth cap:** `MAX_DEPTH` is 30, so KRK finished after about 9.4M nodes, roughly 1 second of a 15-second `movetime`.
4. **LMR:** `lmr_movecount = 1` is always true where it is checked, so every move after the first qualifies at depth 4 or more, including captures and promotions (5.4% of reduced moves). It also ignores history and PV status.
5. **Aggressive pruning:** null-move reduction starts at 5 from depth 2, and the razoring, reverse futility and late-move margins are all tight. `improving` is only used in late move pruning.
6. **History tables:** continuation history ignores piece color, and capture history (up to +/-8192) outweighs MVV-LVA (100-905).

## What passed

- **Perft:** all 6 standard positions matched.
- **Per-move checks during perft:** incremental hashing, undo, `gives_check` and the generator split had zero mismatches.
- **Eval:** color-flip symmetry held on 5 positions.
- **SEE:** 7 of 8 cases passed, and the eighth was an error in the test, not the engine.
- **UBSan:** no reports on `bench 11` and 3 extra positions.
- **Self-play:** 5,880 positions with no illegal moves.

**Coverage gap:** ASan deadlocks at startup on the macOS toolchain used here, and TSan segfaulted without producing a report. Memory and race coverage therefore comes only from the crash tests and reading the code.

## Suggested fix order

1. Bugs 1 and 3, the forfeits and crashes.
2. The `Move` change and `b_ndebug=true`, which are small and do not alter search results.
3. Bug 2, then bugs 4-7.
4. The null-move and razoring fixes, then the strength ideas one at a time under SPRT.
