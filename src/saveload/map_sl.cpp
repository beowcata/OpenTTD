/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file map_sl.cpp Code handling saving and loading of map. */

#include "../stdafx.h"

#include "saveload.h"
#include "saveload_error.hpp"
#include "compat/map_sl_compat.h"

#include "../map_func.h"
#include "../tile_map.h"
#include "../core/bitmath_func.hpp"
#include "../fios.h"

#include "../safeguards.h"

static uint32_t _map_dim_x;
static uint32_t _map_dim_y;

static const SaveLoad _map_desc[] = {
	SaveLoad::Variable<VarFileType::U32>("dim_x", SLE_GLOBAL_ADDRESS(_map_dim_x), SaveLoadVersion::MultipleRoadStops),
	SaveLoad::Variable<VarFileType::U32>("dim_y", SLE_GLOBAL_ADDRESS(_map_dim_y), SaveLoadVersion::MultipleRoadStops),
};

struct MAPSChunkHandler : ChunkHandler {
	MAPSChunkHandler() : ChunkHandler("MAPS", ChunkType::Table) {}

	void Save() const override
	{
		SlTableHeader(_map_desc);

		_map_dim_x = Map::SizeX();
		_map_dim_y = Map::SizeY();

		SlSetArrayIndex(0);
		SlGlobList(_map_desc);
	}

	void Load() const override
	{
		const std::vector<SaveLoad> slt = SlCompatTableHeader(_map_desc, _map_sl_compat);

		if (!IsSavegameVersionBefore(SaveLoadVersion::RiffToArray) && SlIterateArray() == -1) return;
		SlGlobList(slt);
		if (!IsSavegameVersionBefore(SaveLoadVersion::RiffToArray) && SlIterateArray() != -1) SlErrorCorrupt("Too many MAPS entries");

		Map::Allocate(_map_dim_x, _map_dim_y);
	}

	void LoadCheck(size_t) const override
	{
		const std::vector<SaveLoad> slt = SlCompatTableHeader(_map_desc, _map_sl_compat);

		if (!IsSavegameVersionBefore(SaveLoadVersion::RiffToArray) && SlIterateArray() == -1) return;
		SlGlobList(slt);
		if (!IsSavegameVersionBefore(SaveLoadVersion::RiffToArray) && SlIterateArray() != -1) SlErrorCorrupt("Too many MAPS entries");

		_load_check_data.map_size_x = _map_dim_x;
		_load_check_data.map_size_y = _map_dim_y;
	}
};

static constexpr uint MAP_SL_BUF_SIZE = MIN_MAP_SIZE * MIN_MAP_SIZE; ///< Buffer size for saving/loading the map array. Sized to the smallest map.

struct MAPTChunkHandler : ChunkHandler {
	MAPTChunkHandler() : ChunkHandler("MAPT", ChunkType::Riff) {}

	void Load() const override
	{
		std::array<uint8_t, MAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		for (TileIndex i{}; i != size;) {
			SlCopy<VarFileType::U8>(buf);
			for (auto b : buf) Tile(i++).type() = b;
		}
	}

	void Save() const override
	{
		std::array<uint8_t, MAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		SlSetLength(size);
		for (TileIndex i{}; i != size;) {
			for (auto &b : buf) b = Tile(i++).type();
			SlCopy<VarFileType::U8>(buf);
		}
	}
};

struct MAPHChunkHandler : ChunkHandler {
	MAPHChunkHandler() : ChunkHandler("MAPH", ChunkType::Riff) {}

	void Load() const override
	{
		std::array<uint8_t, MAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		for (TileIndex i{}; i != size;) {
			SlCopy<VarFileType::U8>(buf);
			for (auto b : buf) Tile(i++).height() = b;
		}
	}

	void Save() const override
	{
		std::array<uint8_t, MAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		SlSetLength(size);
		for (TileIndex i{}; i != size;) {
			for (auto &b : buf) b = Tile(i++).height();
			SlCopy<VarFileType::U8>(buf);
		}
	}
};

struct MAPOChunkHandler : ChunkHandler {
	MAPOChunkHandler() : ChunkHandler("MAPO", ChunkType::Riff) {}

	void Load() const override
	{
		std::array<uint8_t, MAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		for (TileIndex i{}; i != size;) {
			SlCopy<VarFileType::U8>(buf);
			for (auto b : buf) Tile(i++).m1() = b;
		}
	}

	void Save() const override
	{
		std::array<uint8_t, MAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		SlSetLength(size);
		for (TileIndex i{}; i != size;) {
			for (auto &b : buf) b = Tile(i++).m1();
			SlCopy<VarFileType::U8>(buf);
		}
	}
};

struct MAP2ChunkHandler : ChunkHandler {
	MAP2ChunkHandler() : ChunkHandler("MAP2", ChunkType::Riff) {}

	void Load() const override
	{
		std::array<uint16_t, MAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		for (TileIndex i{}; i != size;) {
			SlCopy(buf.data(), MAP_SL_BUF_SIZE,
				/* In those versions the m2 was 8 bits */
				IsSavegameVersionBefore(SaveLoadVersion::BigMap) ? VarType{VarFileType::U8, VarMemType::U16} : VarTypes::U16
			);
			for (auto b : buf) Tile(i++).m2() = b;
		}
	}

	void Save() const override
	{
		std::array<uint16_t, MAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		SlSetLength(static_cast<uint32_t>(size) * sizeof(uint16_t));
		for (TileIndex i{}; i != size;) {
			for (auto &b : buf) b = Tile(i++).m2();
			SlCopy<VarFileType::U16>(buf);
		}
	}
};

struct M3LOChunkHandler : ChunkHandler {
	M3LOChunkHandler() : ChunkHandler("M3LO", ChunkType::Riff) {}

	void Load() const override
	{
		std::array<uint8_t, MAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		for (TileIndex i{}; i != size;) {
			SlCopy<VarFileType::U8>(buf);
			for (auto b : buf) Tile(i++).m3() = b;
		}
	}

	void Save() const override
	{
		std::array<uint8_t, MAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		SlSetLength(size);
		for (TileIndex i{}; i != size;) {
			for (auto &b : buf) b = Tile(i++).m3();
			SlCopy<VarFileType::U8>(buf);
		}
	}
};

struct M3HIChunkHandler : ChunkHandler {
	M3HIChunkHandler() : ChunkHandler("M3HI", ChunkType::Riff) {}

	void Load() const override
	{
		std::array<uint8_t, MAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		for (TileIndex i{}; i != size;) {
			SlCopy<VarFileType::U8>(buf);
			for (auto b : buf) Tile(i++).m4() = b;
		}
	}

	void Save() const override
	{
		std::array<uint8_t, MAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		SlSetLength(size);
		for (TileIndex i{}; i != size;) {
			for (auto &b : buf) b = Tile(i++).m4();
			SlCopy<VarFileType::U8>(buf);
		}
	}
};

struct MAP5ChunkHandler : ChunkHandler {
	MAP5ChunkHandler() : ChunkHandler("MAP5", ChunkType::Riff) {}

	void Load() const override
	{
		std::array<uint8_t, MAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		for (TileIndex i{}; i != size;) {
			SlCopy<VarFileType::U8>(buf);
			for (auto b : buf) Tile(i++).m5() = b;
		}
	}

	void Save() const override
	{
		std::array<uint8_t, MAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		SlSetLength(size);
		for (TileIndex i{}; i != size;) {
			for (auto &b : buf) b = Tile(i++).m5();
			SlCopy<VarFileType::U8>(buf);
		}
	}
};

struct MAPEChunkHandler : ChunkHandler {
	MAPEChunkHandler() : ChunkHandler("MAPE", ChunkType::Riff) {}

	void Load() const override
	{
		uint size = Map::Size();

		if (IsSavegameVersionBefore(SaveLoadVersion::BridgeWormhole)) {
			/* Since this loads 4 tiles per read byte, amend the buffer size to suit. */
			std::array<uint8_t, MAP_SL_BUF_SIZE / 4> buf;
			for (TileIndex i{}; i != size;) {
				SlCopy<VarFileType::U8>(buf);
				for (auto b : buf) {
					Tile(i++).m6() = GB(b, 0, 2);
					Tile(i++).m6() = GB(b, 2, 2);
					Tile(i++).m6() = GB(b, 4, 2);
					Tile(i++).m6() = GB(b, 6, 2);
				}
			}
		} else {
			std::array<uint8_t, MAP_SL_BUF_SIZE> buf;
			for (TileIndex i{}; i != size;) {
				SlCopy<VarFileType::U8>(buf);
				for (auto b : buf) Tile(i++).m6() = b;
			}
		}
	}

	void Save() const override
	{
		std::array<uint8_t, MAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		SlSetLength(size);
		for (TileIndex i{}; i != size;) {
			for (auto &b : buf) b = Tile(i++).m6();
			SlCopy<VarFileType::U8>(buf);
		}
	}
};

struct MAP7ChunkHandler : ChunkHandler {
	MAP7ChunkHandler() : ChunkHandler("MAP7", ChunkType::Riff) {}

	void Load() const override
	{
		std::array<uint8_t, MAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		for (TileIndex i{}; i != size;) {
			SlCopy<VarFileType::U8>(buf);
			for (auto b : buf) Tile(i++).m7() = b;
		}
	}

	void Save() const override
	{
		std::array<uint8_t, MAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		SlSetLength(size);
		for (TileIndex i{}; i != size;) {
			for (auto &b : buf) b = Tile(i++).m7();
			SlCopy<VarFileType::U8>(buf);
		}
	}
};

/** The tiles on the layers. Only the few that are in use are written, and nothing at all when there are none. */
struct LAYRChunkHandler : ChunkHandler {
	LAYRChunkHandler() : ChunkHandler("LAYR", ChunkType::Riff) {}

	static constexpr size_t RECORD_SIZE = 16; ///< Tile index and all twelve bytes of map data.

	void Load() const override
	{
		for (size_t left = SlGetFieldLength() / RECORD_SIZE; left != 0; left--) {
			uint32_t index = 0;
			for (int i = 0; i < 4; i++) index = index << 8 | SlReadByte();
			std::array<uint8_t, 12> b;
			for (auto &v : b) v = SlReadByte();
			if (!IsLayerTile(TileIndex{index})) SlErrorCorrupt("Invalid layer tile");

			Tile t(index);
			t.type() = b[0];
			t.height() = b[1];
			t.m1() = b[2];
			t.m2() = b[3] << 8 | b[4];
			t.m3() = b[5];
			t.m4() = b[6];
			t.m5() = b[7];
			t.m6() = b[8];
			t.m7() = b[9];
			t.m8() = b[10] << 8 | b[11];
			Map::EnableLayers();
		}
	}

	void Save() const override
	{
		size_t count = 0;
		for (auto t : Map::IterateLayers()) {
			if (!IsTileType(t, TileType::Clear)) count++;
		}
		SlSetLength(count * RECORD_SIZE);
		for (Tile t : Map::IterateLayers()) {
			if (IsTileType(t, TileType::Clear)) continue;
			uint32_t index = static_cast<TileIndex>(t).base();
			for (int i = 24; i >= 0; i -= 8) SlWriteByte(GB(index, i, 8));
			for (uint8_t v : {t.type(), t.height(), t.m1(), static_cast<uint8_t>(t.m2() >> 8), static_cast<uint8_t>(t.m2()), t.m3(), t.m4(), t.m5(),
					t.m6(), t.m7(), static_cast<uint8_t>(t.m8() >> 8), static_cast<uint8_t>(t.m8())}) SlWriteByte(v);
		}
	}
};

struct MAP8ChunkHandler : ChunkHandler {
	MAP8ChunkHandler() : ChunkHandler("MAP8", ChunkType::Riff) {}

	void Load() const override
	{
		std::array<uint16_t, MAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		for (TileIndex i{}; i != size;) {
			SlCopy<VarFileType::U16>(buf);
			for (auto b : buf) Tile(i++).m8() = b;
		}
	}

	void Save() const override
	{
		std::array<uint16_t, MAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		SlSetLength(static_cast<uint32_t>(size) * sizeof(uint16_t));
		for (TileIndex i{}; i != size;) {
			for (auto &b : buf) b = Tile(i++).m8();
			SlCopy<VarFileType::U16>(buf);
		}
	}
};

/** Tiles with a shape of their own, that does not follow from the shared corners. */
struct SHAPChunkHandler : ChunkHandler {
	SHAPChunkHandler() : ChunkHandler("SHAP", ChunkType::Riff) {}

	static constexpr size_t RECORD_SIZE = 6; ///< Tile index and shape.

	void Load() const override
	{
		for (size_t left = SlGetFieldLength() / RECORD_SIZE; left != 0; left--) {
			uint32_t index = 0;
			for (int i = 0; i < 4; i++) index = index << 8 | SlReadByte();
			uint16_t shape = SlReadByte() << 8;
			shape |= SlReadByte();
			if (index >= Map::Size() || !HasBit(shape, 15)) SlErrorCorrupt("Invalid shape");
			Map::Shape(TileIndex{index}) = shape;
			Map::EnableShapes(OwnShapeZ(shape) + 2);
		}
	}

	void Save() const override
	{
		size_t count = 0;
		for (TileIndex t : Map::Iterate()) {
			if (GetOwnShape(t) != 0) count++;
		}
		SlSetLength(count * RECORD_SIZE);
		for (TileIndex t : Map::Iterate()) {
			const uint16_t shape = GetOwnShape(t);
			if (shape == 0) continue;
			for (int i = 24; i >= 0; i -= 8) SlWriteByte(GB(t.base(), i, 8));
			SlWriteByte(GB(shape, 8, 8));
			SlWriteByte(GB(shape, 0, 8));
		}
	}
};

static const MAPSChunkHandler MAPS;
static const MAPTChunkHandler MAPT;
static const MAPHChunkHandler MAPH;
static const MAPOChunkHandler MAPO;
static const MAP2ChunkHandler MAP2;
static const M3LOChunkHandler M3LO;
static const M3HIChunkHandler M3HI;
static const MAP5ChunkHandler MAP5;
static const MAPEChunkHandler MAPE;
static const MAP7ChunkHandler MAP7;
static const MAP8ChunkHandler MAP8;
static const LAYRChunkHandler LAYR;
static const SHAPChunkHandler SHAP;
static const ChunkHandlerRef map_chunk_handlers[] = {
	MAPS,
	MAPT,
	MAPH,
	MAPO,
	MAP2,
	M3LO,
	M3HI,
	MAP5,
	MAPE,
	MAP7,
	MAP8,
	LAYR,
	SHAP,
};

extern const ChunkHandlerTable _map_chunk_handlers(map_chunk_handlers);
