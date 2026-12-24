
#include <charconv>
#include <sstream>
#include <span>

#include <messier/engine.hpp>
#include <messier/log.hpp>
#include <messier/misc.hpp>
#include <messier/search/evaluate.hpp>
#include <messier/search/parameters.hpp>

namespace Engine {
	Engine::Engine(int argc, char** argv, bool debug) : 
        m_debug(debug),  
        m_should_close(false), 
		m_options(),
		m_table(DEFAULT_CAPACITY),
        m_worker(m_table)
	{ 
		Search::compute_lmx_parameters();

		// Parse command line arguments
		for (int i = 1; i < argc; ++i) {
			std::string arg = argv[i];

			if (arg.find("--uci=") != std::string::npos) {
				std::string raw_commands = arg.substr(arg.find("=") + 1);
				std::vector<std::string> commands = tokenize(raw_commands, ';');

				for (auto& cmd : commands) {
					UCI_parse_command(cmd);
				}
			}
		}
	};

	/*
	 * Optimize the time for the next search based on given info 
	 */
	void Engine::optimize(Search::SearchConfig& config, int time, int inc) 
	{
		if (time < 0) time = 5000;

		// Consider the overhead lost during uci communication and subtract it to the avilable time
		const int overhead = std::min(tm_overhead_ms, time / 2);
		time -= overhead;

		auto set_limits = [&](float base, float max_usage) {
			const float hard = std::min(tm_hard_multiplier * base, max_usage * time);
			const float soft = std::min(base, hard);

			config.search_soft_time = (u64) soft;
			config.search_end_time  = config.search_start_time + (u64) hard;
		};

		// If given how long should a move take then we use that for our search
		if (config.movetimeset) {
			config.search_end_time = config.search_start_time + time;
		}

		// If we are given how much time a player has left and how many more moves should the player make
		else if (config.timeset && config.movestogo != 0) {
			const float base = tm_movestogo_fraction * time / config.movestogo;
			set_limits(base, config.movestogo == 1 ? tm_max_last_move_usage : tm_max_movestogo_usage);
		}
		
		// If we are given only how much time is left then we define an arbitrary move time
		else if (config.timeset) {
			const float base = tm_clock_fraction * time + tm_increment_fraction * inc;
			set_limits(base, tm_max_clock_usage);
		}
	}

	void Engine::new_game() 
	{
		m_board.reset();
		m_worker.clear();
		m_table.clear();
	}

	void Engine::UCI_command_loop() 
	{
		std::string command;
		
		while (!m_should_close) {
			if (!std::getline(std::cin, command)) {
				break;
			}

			if (!command.length()) {
				continue;
			}

			// Parse the command
			UCI_parse_command(command);
		}

	}

	void Engine::UCI_parse_command(const std::string& input)
	{
		std::istringstream stream(input);
		std::vector<std::string> tokens;
		std::string token;
		while (stream >> token)
			tokens.push_back(token);
		if (tokens.empty()) return;

		auto valid_number = [&](size_t index) {
			if (index >= tokens.size()) return false;
			int value;
			const std::string& text = tokens[index];
			auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
			return error == std::errc() && end == text.data() + text.size() && value >= 0;
		};

        auto find = [&](const std::string& needle) {
            for (ssize_t i = 0; i < tokens.size(); ++i) {
                if (tokens[i] == needle) return i;
            }
            return (ssize_t)-1;
        };

		if (tokens[0] == "position") {
			if (tokens.size() < 2) return;
			if (tokens[1] != "startpos" && tokens[1] != "fen") return;
			if (tokens[1] == "fen" && (tokens.size() < 8 || !valid_number(6) || !valid_number(7))) return;
			m_board.reset();

			if (tokens[1] == "startpos") 
				Position::set(START_POSITION, m_board);

			else if (tokens[1] == "fen") 
				Position::set(input.substr(input.find("fen") + 4, std::string::npos), m_board);

            ssize_t m = find("moves");
			if (m != -1) {
                std::span<std::string> moves(tokens.begin() + m + 1, tokens.end());
				for (const std::string& move : moves) {
					Move m = Move::from_string(move);
					auto match_lambda = [&m](Move _m) {
						if (m.is_promotion()) {
							// If the move is a promotion, Move::from_string() only loaded the promotion type (since captures are inferred by the current position).
							// Then, we just look for the move with the same (to, from) and promotion type
							return (_m.to_from() == m.to_from()) && ((_m.flags() & ~MoveFlags::CAPTURE) == m.flags());
						}

						return (_m.to_from() == m.to_from());
					};

					if (m_board.turn() == Color::WHITE) {
						MoveList<GenType::LEGAL, WHITE> move_list(m_board);
						Move *match = std::find_if(move_list.begin(), move_list.end(), match_lambda);
						if (match != move_list.end()) m_board.play<WHITE>(*match);
					}
					else if (m_board.turn() == Color::BLACK) {
						MoveList<GenType::LEGAL, BLACK> move_list(m_board);
						Move *match = std::find_if(move_list.begin(), move_list.end(), match_lambda);
						if (match != move_list.end()) m_board.play<BLACK>(*match);
					}
				}
			}
		}

		else if (tokens[0] == "printpos") {
			std::cout << m_board << std::endl;
		}

		else if (tokens[0] == "uci") {
			std::cout << "id name " << "Messier v1.0" << std::endl;
			std::cout << "id author Ilias \"narr0w\" El Fourati" << std::endl;
			std::cout << "option name Hash type spin default " << int((DEFAULT_CAPACITY * sizeof(Cluster)) / (1024ULL * 1024ULL)) << " min 1 max 2048" << std::endl;
			std::cout << "option name Threads type spin default 1 min 1 max 1" << std::endl;
			std::cout << "uciok" << std::endl;
		}

		else if (tokens[0] == "debug") {
			// Toggle debug
            m_debug ^= true;
			if (m_debug) LOG_INFO("Debug enabled");
			else LOG_INFO("Debug disabled");
		}

		else if (tokens[0] == "isready") {
			std::cout << "readyok" << std::endl;
		}	

		else if (tokens[0] == "setoption") {
			if (tokens.size() < 5) {
				std::cout << "Invalid setoption format" << std::endl;
				return;
			}

			if (tokens.at(2) == "Hash") {
				if (!valid_number(4) || std::stoi(tokens[4]) < 1 || std::stoi(tokens[4]) > 2048) return;
				size_t table_size = std::stoi(tokens.at(4));

				m_options.hash_table_size_mb = table_size;
				m_table.clear();
				m_table.resize((table_size * 1024 * 1024) / sizeof(Cluster));
			}
			
			else if (tokens.at(2) == "Threads") {
				if (!valid_number(4) || std::stoi(tokens[4]) != 1) return;
				m_options.threads = std::stoi(tokens.at(4));

				// TODO
			}
        
			else {
				std::cout << "Unknown command: " << input << std::endl;
			}
		}

		else if (tokens[0] == "ucinewgame") {
			new_game();
		}

		else if (tokens[0] == "stop") {
			m_worker.stop();
		}

		else if (tokens[0] == "quit" or tokens[0] == "exit") {
			m_worker.stop();

			m_should_close = true;
		}

		else if (tokens[0] == "bench") {
			if (tokens.size() > 1 && !valid_number(tokens[1] == "nodes" ? 2 : 1)) return;
			Search::SearchConfig cfg = {0};
			cfg.max_depth = MAX_DEPTH;

			if (tokens.size() > 2 && tokens[1] == "nodes") {
				cfg.nodeset = true;
				cfg.nodeslimit = std::stoi(tokens[2]);
			}
			else if (tokens.size() > 1) {
				cfg.max_depth = std::stoi(tokens[1]);
			}

			m_worker.bench(cfg);
		}

		else if (tokens[0] == "go") {
			for (size_t i = 1; i < tokens.size(); ++i) {
				if (tokens[i] == "wtime" || tokens[i] == "btime" || tokens[i] == "winc" || tokens[i] == "binc"
					|| tokens[i] == "movestogo" || tokens[i] == "movetime" || tokens[i] == "depth" || tokens[i] == "nodes") {
					if (!valid_number(++i)) return;
				}
				else if (tokens[i] == "searchmoves") {
					if (++i >= tokens.size() || Move::from_string(tokens[i]) == Move::none()) return;
				}
			}

			m_worker.stop();

			if (!m_board)
				Position::set(START_POSITION, m_board);

			int depth = -1, time = 0, inc = 0;
			Search::SearchConfig cfg = {0};

			for (size_t i = 0; i < tokens.size(); ++i) {
				if (tokens.at(i) == "infinite") {
					cfg.infinite = true;
				}

				else if (tokens.at(i) == "binc" and m_board.turn() == BLACK) {
					inc = std::stoi(tokens.at(i + 1));
				}

				else if (tokens.at(i) == "winc" and m_board.turn() == WHITE) {
					inc = std::stoi(tokens.at(i + 1));
				}

				else if (tokens.at(i) == "btime" and m_board.turn() == BLACK) {
					time = std::stoi(tokens.at(i + 1));
					cfg.timeset = true;
				}

				else if (tokens.at(i) == "wtime" and m_board.turn() == WHITE) {
					time = std::stoi(tokens.at(i + 1));
					cfg.timeset = true;
				}

				else if (tokens.at(i) == "movestogo") {
					cfg.movestogo = std::stoi(tokens.at(i + 1));
				}

				else if (tokens.at(i) == "movetime") {
					time = std::stoi(tokens.at(i + 1));
					cfg.movetimeset = true;
					cfg.timeset     = true;
				}

				else if (tokens.at(i) == "depth") {
					depth = std::stoi(tokens.at(i + 1));
				}

				else if (tokens.at(i) == "nodes") {
					cfg.nodeset = true;
					cfg.nodeslimit = std::stoi(tokens.at(i + 1));
				}

				else if (tokens.at(i) == "searchmoves") {
					cfg.searchmove = Move::from_string(tokens.at(i + 1));
				}
			}

			if (depth == -1 || depth > MAX_DEPTH) {
				depth = MAX_DEPTH;
			}

			cfg.search_start_time = time_ms();
			cfg.max_depth = depth;
			cfg.quiescence_depth = 5;

			// Optimize time available for this search
			optimize(cfg, time, inc);

            LOG_INFO("command: {}", input); 
            LOG_INFO("time: {}", time); 
            LOG_INFO("start: {}", cfg.search_start_time); 
            LOG_INFO("stop: {}", cfg.search_end_time); 
            LOG_INFO("movetime: {}", cfg.search_end_time - cfg.search_start_time); 
            LOG_INFO("depth: {}", cfg.max_depth); 
            LOG_INFO("timeset: {}", cfg.timeset); 
            LOG_INFO("nodeset: {}", cfg.nodeset); 

			m_worker.run(m_board, cfg);
		}

		/* Debug command */
		else if (tokens[0] == "probe") {
			if (tokens.size() < 7 || !valid_number(5) || !valid_number(6)) return;
			Position p;	
			Position::set(input.substr(input.find(' ') + 1), p);

			auto [hit, entry] = m_table.probe(p.get_hash());

			if (!hit)
				return;

			auto depth = entry->depth;
			auto flags = entry->flags;

			LOG_INFO("Root info:  Score: {}, Eval: {}, Move: {}, Flags: {}, Depth: {}", entry->score, entry->eval, entry->move, flags, depth);

			if (p.turn() == WHITE) {
				MoveList<GenType::LEGAL, WHITE> ml(p);
				for (auto& move : ml) {
					p.play<WHITE>(move);
					auto [hit, entry] = m_table.probe(p.get_hash());

					auto depth = entry->depth;
					auto flags = entry->flags;

					if (hit)
						LOG_INFO("Child info: Move: {} Score: {}, Eval: {}, Move: {}, Flags: {}, Depth: {}", move, entry->score, entry->eval, entry->move, flags, depth);

					p.undo<WHITE>(move);
				}
			}
			else {
				MoveList<GenType::LEGAL, BLACK> ml(p);
				for (auto& move : ml) {
					p.play<BLACK>(move);
					auto [hit, entry] = m_table.probe(p.get_hash());

					auto depth = entry->depth;
					auto flags = entry->flags;

					if (hit)
						LOG_INFO("Child info: Move: {} Score: {}, Eval: {}, Move: {}, Flags: {}, Depth: {}", move, entry->score, entry->eval, entry->move, flags, depth);

					p.undo<BLACK>(move);
				}
			}
		}

		else if (tokens[0] == "eval") {
			if (tokens.size() < 7 || !valid_number(5) || !valid_number(6)) return;
			Position p;	
			Position::set(input.substr(input.find(' ') + 1), p);

			std::cout << "cp: " << evaluate(p) * (p.turn() == WHITE ? 1 : -1);
		}
	}
} // namespace Engine
