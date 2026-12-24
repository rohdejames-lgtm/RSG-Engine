// Collision tree cache: file layout and checks.
// Idea from OpenXRay xrCDB.cpp (PR #1881) and IX-Ray Collision/xrCDB.cpp; the layout and the
// checks here are our own. Plain C++ on purpose: tests/cdb_cache builds this file with g++.
#pragma once

#include <stdio.h>
#include <string.h>

namespace cdb_tree_cache
{
	const u32 file_magic = 0x54424443; // "CDBT"
	// Raise when the tree builder, its split rules or the node layout change
	const u32 file_version = 1;
	// The checksum is taken in pieces of this many nodes, the same when writing and reading
	const u32 chunk_nodes = 256;

	struct header
	{
		u32 magic;
		u32 version;
		u32 pointer_size;
		u32 node_size;
		u32 verts_count;
		u32 tris_count;
		u32 source_crc; // checksum of the vertices and triangles the tree was built from
		u32 nodes_count;
		u32 nodes_crc; // checksum of the nodes as they are in the file
	};

	template <class Node>
	inline header make_header(u32 verts_count, u32 tris_count, u32 source_crc, u32 nodes_count)
	{
		header H;
		H.magic = file_magic;
		H.version = file_version;
		H.pointer_size = u32(sizeof(void*));
		H.node_size = u32(sizeof(Node));
		H.verts_count = verts_count;
		H.tris_count = tris_count;
		H.source_crc = source_crc;
		H.nodes_count = nodes_count;
		H.nodes_crc = 0;
		return H;
	}

	// A link is (triangle << 1) | 1 for a leaf, else a pointer to another node of the array.
	// In the file a pointer is stored as (node index << 1).
	template <class Node>
	inline void store_link(uintptr_t& link, const Node* nodes)
	{
		if (!(link & 1))
			link = uintptr_t((const Node*)link - nodes) << 1;
	}

	template <class Node>
	inline bool restore_link(uintptr_t& link, Node* nodes, u32 self, const header& H)
	{
		if (link & 1)
			return (link >> 1) < H.tris_count;

		// The builder numbers a child after its parent, so a valid file has no loops
		const uintptr_t index = link >> 1;
		if ((index <= self) || (index >= H.nodes_count))
			return false;

		link = uintptr_t(nodes + index);
		return true;
	}

	// crc(data, bytes, start) returns the checksum of data continued from start.
	// Writes the header and the nodes; false if anything could not be written.
	template <class Node, class Crc>
	inline bool write(FILE* file, header H, const Node* nodes, Crc crc)
	{
		if (fwrite(&H, sizeof(H), 1, file) != 1)
			return false;

		Node buffer[chunk_nodes];
		u32 sum = 0;
		for (u32 done = 0; done < H.nodes_count;)
		{
			const u32 left = H.nodes_count - done;
			const u32 count = (left < chunk_nodes) ? left : chunk_nodes;
			memcpy((void*)buffer, (const void*)(nodes + done), count * sizeof(Node));
			for (u32 i = 0; i < count; ++i)
			{
				store_link(buffer[i].mData, nodes);
				store_link(buffer[i].mData2, nodes);
			}
			sum = crc((const void*)buffer, count * sizeof(Node), sum);
			if (fwrite((const void*)buffer, sizeof(Node), count, file) != count)
				return false;
			done += count;
		}

		H.nodes_crc = sum;
		if (fseek(file, 0, SEEK_SET))
			return false;
		if (fwrite(&H, sizeof(H), 1, file) != 1)
			return false;
		return (fflush(file) == 0);
	}

	// False unless the file starts with exactly the expected header (the node checksum aside)
	inline bool read_header(FILE* file, const header& expected, header& H)
	{
		if (fread(&H, sizeof(H), 1, file) != 1)
			return false;

		header same = H;
		same.nodes_crc = expected.nodes_crc;
		return (memcmp(&same, &expected, sizeof(header)) == 0);
	}

	// Reads the nodes into "nodes" (room for H.nodes_count) and turns stored links into pointers.
	// False on a short or long file, a wrong checksum or a link the builder cannot have made;
	// "nodes" is then of no use.
	template <class Node, class Crc>
	inline bool read_nodes(FILE* file, const header& H, Node* nodes, Crc crc)
	{
		if (fread((void*)nodes, sizeof(Node), H.nodes_count, file) != H.nodes_count)
			return false;
		if (fgetc(file) != EOF)
			return false;

		u32 sum = 0;
		for (u32 done = 0; done < H.nodes_count;)
		{
			const u32 left = H.nodes_count - done;
			const u32 count = (left < chunk_nodes) ? left : chunk_nodes;
			sum = crc((const void*)(nodes + done), count * sizeof(Node), sum);
			done += count;
		}
		if (sum != H.nodes_crc)
			return false;

		for (u32 i = 0; i < H.nodes_count; ++i)
		{
			if (!restore_link(nodes[i].mData, nodes, i, H))
				return false;
			if (!restore_link(nodes[i].mData2, nodes, i, H))
				return false;
		}
		return true;
	}
}
