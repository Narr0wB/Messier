#include <messier/movegen/position.hpp>
#include <messier/movegen/tables.hpp>
#include <messier/misc.hpp>
#include <sstream>

//Zobrist keys for each piece and each square
//Used to incrementally update the hash key of a position
u64 zobrist::zobrist_table[NPIECES][NSQUARES];
u64 zobrist::side_to_move[NCOLORS];
u64 zobrist::castling_rights[16];
u64 zobrist::enps_file[8];

//Initializes the zobrist table with random 64-bit numbers
void zobrist::initialise_zobrist_keys() {
	PRNG rng(70026072);
	for (int i = 0; i < NPIECES - 1; i++)
		for (int j = 0; j < NSQUARES; j++)
			zobrist::zobrist_table[i][j] = rng.rand<u64>();

	for (int j = 0; j < NSQUARES; j++)
		zobrist::zobrist_table[NO_PIECE][j] = 0;
		
	for (int i = 0; i < 16; ++i)
		zobrist::castling_rights[i] = rng.rand<u64>();

	for (int i = 0; i < 8; ++i)
		zobrist::enps_file[i] = rng.rand<u64>();

	zobrist::side_to_move[0] = 0;
	zobrist::side_to_move[1] = rng.rand<u64>();
}

//Pretty-prints the position (including FEN and hash key)
std::ostream& operator<< (std::ostream& os, const Position& p) {
	const char* s = "   +---+---+---+---+---+---+---+---+\n";
	const char* t = "     A   B   C   D   E   F   G   H\n";
	os << t;
	for (int i = 56; i >= 0; i -= 8) {
		os << s << " " << i / 8 + 1 << " ";
		for (int j = 0; j < 8; j++)
			os << "| " << PIECE_STR[p.board[i + j]] << " ";
		os << "| " << i / 8 + 1 << "\n";
	}
	os << s;
	os << t << "\n";

	os << "FEN: " << p.fen() << "\n";
	os << "Hash: 0x" << std::hex << p.hash << std::dec << "\n";

	return os;
}

//Returns the FEN (Forsyth-Edwards Notation) representation of the position
std::string Position::fen() const {
	std::ostringstream fen;
	int empty;

	for (int i = 56; i >= 0; i -= 8) {
		empty = 0;
		for (int j = 0; j < 8; j++) {
			Piece p = board[i + j];
			if (p == NO_PIECE) empty++;
			else {
				fen << (empty == 0 ? "" : std::to_string(empty))
					<< PIECE_STR[p];
				empty = 0;
			}
		}

		if (empty != 0) fen << empty;
		if (i > 0) fen << '/';
	}

	fen << (side_to_play == WHITE ? " w " : " b ")
		<< (history[game_ply].entry & WHITE_OO_MASK ? "" : "K")
		<< (history[game_ply].entry & WHITE_OOO_MASK ? "" : "Q")
		<< (history[game_ply].entry & BLACK_OO_MASK ? "" : "k")
		<< (history[game_ply].entry & BLACK_OOO_MASK ? "" : "q")
		<< (history[game_ply].castling ? " " : "- ")
		<< (history[game_ply].epsq == NO_SQUARE ? "-" : SQSTR[history[game_ply].epsq])
		<< " " << halfmove
		<< " " << fullmove;

	return fen.str();
}

//Updates a position according to an FEN string
// TODO: Add support for reading the enps square, and the move counter
void Position::set(const std::string& fen, Position& p) {
	p.reset();
	auto tokens = tokenize(fen, ' ');

	int square = a8;
	for (char ch : tokens[0]) {
		if (isdigit(ch))
			square += (ch - '0') * EAST;
		else if (ch == '/')
			square += 2 * SOUTH;
		else
			p.put_piece(Piece(PIECE_STR.find(ch)), Square(square++));
	}

	p.side_to_play = tokens[1] == "w" ? WHITE : BLACK;
	p.hash ^= zobrist::side_to_move[p.side_to_play];

	p.history[p.game_ply].entry = ALL_CASTLING_MASK;
	p.history[p.game_ply].castling = 0;
	for (char c : tokens[2]) {
		switch (c) {
			case 'K':
				p.history[p.game_ply].entry &= ~WHITE_OO_MASK;
				p.history[p.game_ply].castling |= (1 << 3);
				break;
			case 'Q':
				p.history[p.game_ply].entry &= ~WHITE_OOO_MASK;
				p.history[p.game_ply].castling |= (1 << 2);
				break;
			case 'k':
				p.history[p.game_ply].entry &= ~BLACK_OO_MASK;
				p.history[p.game_ply].castling |= (1 << 1);
				break;
			case 'q':
				p.history[p.game_ply].entry &= ~BLACK_OOO_MASK;
				p.history[p.game_ply].castling |= (1 << 0);
				break;
		}
	}

	for (int i = 0; i < NSQUARES; ++i) {
		if (std::string(SQSTR[i]) == tokens[3]) {
			Square epsq = static_cast<Square>(i);
			Bitboard ep_attackers = p.side_to_play == WHITE
				? (pawn_attacks<BLACK>(epsq) & p.bitboard_of(WHITE, PAWN))
				: (pawn_attacks<WHITE>(epsq) & p.bitboard_of(BLACK, PAWN));
			if (ep_attackers) {
				p.history[p.game_ply].epsq = epsq;
				p.hash ^= zobrist::enps_file[file_of(epsq)];
			}
			break;
		}
	}

	p.halfmove = std::stoi(tokens[4]);
	p.fullmove = std::stoi(tokens[5]);

	p.hash ^= zobrist::castling_rights[p.castling()];
}
	

//Moves a piece to a (possibly empty) square on the board and updates the hash
void Position::move_piece(Square from, Square to) {
	hash ^= zobrist::zobrist_table[board[from]][from] ^ zobrist::zobrist_table[board[from]][to]
		^ zobrist::zobrist_table[board[to]][to];
	Bitboard mask = SQUARE_BB[from] | SQUARE_BB[to];
	piece_bb[board[from]] ^= mask;
	piece_bb[board[to]] &= ~mask;

	Piece pc = board[to];
	board[to] = board[from];
	board[from] = NO_PIECE;

	if (pc != NO_PIECE) 
		color_of(pc) == WHITE ? white_material -= piece_value[type_of(pc)] : black_material -= piece_value[type_of(pc)];
}

//Moves a piece to an empty square. Note that it is an error if the <to> square contains a piece
void Position::move_piece_quiet(Square from, Square to) {
	hash ^= zobrist::zobrist_table[board[from]][from] ^ zobrist::zobrist_table[board[from]][to];
	piece_bb[board[from]] ^= (SQUARE_BB[from] | SQUARE_BB[to]);
	board[to] = board[from];
	board[from] = NO_PIECE;
}

void Position::reset()
{
	game_ply = 0;
	hash = 0;
	side_to_play = WHITE;

	white_material = 0;
	black_material = 0;

	halfmove = 0;
	fullmove = 0;

	for (int i = 0; i < NPIECES; ++i) {
		piece_bb[i] = 0;
	}

	for (int i = 0; i < NSQUARES; ++i) {
		board[i] = NO_PIECE;
	}

	for (int i = 0; i < HISTORY_LEN; ++i) {
		history[i] = UndoInfo();
	}
}

bool Position::is_pseudo_legal(const Move& m) 
{
	if (m == Move::none())
		return false;

	const Color to_play = side_to_play;
	const Bitboard occ  = all_pieces<WHITE>() | all_pieces<BLACK>();
	const MoveFlags f   = m.flags();
	const Square from   = m.from();
	const Square to     = m.to();

	if (from == to)
		return false;

	const Piece p1 = at(from);
	const Piece p2 = at(to);

	if (p1 == NO_PIECE || color_of(p1) != to_play) 
		return false;

	if (f == MoveFlags::EN_PASSANT) {
		if (p2 != NO_PIECE)
			return false;
	}
	else if (m.is_capture()) {
		if (p2 == NO_PIECE || color_of(p2) == to_play || type_of(p2) == KING)
			return false;
	}
	else {
		if (p2 != NO_PIECE)
			return false;
	}

	switch (type_of(p1)) {
		case PAWN: {
			const Direction up   = to_play == WHITE ? NORTH : SOUTH;
			const Rank promo_rk  = to_play == WHITE ? Rank::RANK8 : Rank::RANK1;
			const Rank start_rk  = to_play == WHITE ? Rank::RANK2 : Rank::RANK7;
			const Bitboard p_atk = to_play == WHITE ? pawn_attacks<WHITE>(from) : pawn_attacks<BLACK>(from);

			switch (f) {
				case MoveFlags::QUIET:
					return rank_of(to) != promo_rk && to == from + up;
				case MoveFlags::DOUBLE_PUSH:
					return rank_of(from) == start_rk && to == from + up + up && at(from + up) == NO_PIECE;
				case MoveFlags::CAPTURE:
					return rank_of(to) != promo_rk && (p_atk & bitboard_at(to));
				case MoveFlags::EN_PASSANT:
					return history[game_ply].epsq != NO_SQUARE
						&& to == history[game_ply].epsq
						&& (p_atk & bitboard_at(to))
						&& at(to - up) == make_piece(~to_play, PAWN);
				case MoveFlags::PR_KNIGHT:
				case MoveFlags::PR_BISHOP:
				case MoveFlags::PR_ROOK:
				case MoveFlags::PR_QUEEN:
					return rank_of(to) == promo_rk && to == from + up;
				case MoveFlags::PC_KNIGHT:
				case MoveFlags::PC_BISHOP:
				case MoveFlags::PC_ROOK:
				case MoveFlags::PC_QUEEN:
					return rank_of(to) == promo_rk && (p_atk & bitboard_at(to));
				default:
					return false;
			}
		}
		case KNIGHT: {
			if (f != MoveFlags::QUIET && f != MoveFlags::CAPTURE) return false;
			return attacks<KNIGHT>(from, occ) & bitboard_at(to);
		}
		case BISHOP: {
			if (f != MoveFlags::QUIET && f != MoveFlags::CAPTURE) return false;
			return attacks<BISHOP>(from, occ) & bitboard_at(to);
		}
		case ROOK: {
			if (f != MoveFlags::QUIET && f != MoveFlags::CAPTURE) return false;
			return attacks<ROOK>(from, occ) & bitboard_at(to);
		}
		case QUEEN: {
			if (f != MoveFlags::QUIET && f != MoveFlags::CAPTURE) return false;
			return attacks<QUEEN>(from, occ) & bitboard_at(to);
		}
		case KING: {
			if (f == MoveFlags::OO) {
				const bool valid = (history[game_ply].castling & (to_play == WHITE ? (1 << 3) : (1 << 1)))
					&& !(to_play == WHITE ? in_check<WHITE>() : in_check<BLACK>())
					&& !(occ & (to_play == WHITE ? oo_blockers_mask<WHITE>() : oo_blockers_mask<BLACK>()));

				const Square correct_from = to_play == WHITE ? Square::e1 : Square::e8;
				const Square correct_to   = to_play == WHITE ? Square::g1 : Square::g8;

				return valid && (from == correct_from) && (to == correct_to);
			}

			if (f == MoveFlags::OOO) {
				const bool valid = (history[game_ply].castling & (to_play == WHITE ? (1 << 2) : (1 << 0)))
					&& !(to_play == WHITE ? in_check<WHITE>() : in_check<BLACK>())
					&& !(occ & (to_play == WHITE ? ooo_blockers_mask<WHITE>() : ooo_blockers_mask<BLACK>()));

				const Square correct_from = to_play == WHITE ? Square::e1 : Square::e8;
				const Square correct_to   = to_play == WHITE ? Square::c1 : Square::c8;

				return valid && (from == correct_from) && (to == correct_to);
			}

			if (f != MoveFlags::QUIET && f != MoveFlags::CAPTURE) return false;
			return attacks<KING>(from, occ) & bitboard_at(to);
		}
		default:
			return false;
	}
}