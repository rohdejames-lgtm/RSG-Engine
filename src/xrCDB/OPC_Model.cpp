///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/*
 *	OPCODE - Optimized Collision Detection
 *	Copyright (C) 2001 Pierre Terdiman
 *	Homepage: http://www.codercorner.com/Opcode.htm
 */
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/**
 *	Contains code for OPCODE models.
 *	\file		OPC_Model.cpp
 *	\author		Pierre Terdiman
 *	\date		March, 20, 2001
 */
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/**
 *	The main collision wrapper, for all trees. Supported trees are:
 *	- Normal trees (2*N-1 nodes, full size)
 *	- No-leaf trees (N-1 nodes, full size)
 *	- Quantized trees (2*N-1 nodes, half size)
 *	- Quantized no-leaf trees (N-1 nodes, half size)
 *
 *	Usage:
 *
 *	1) Build an OPCODE_Model using a creation structure:
 *
 *	\code
 *		OPCODE_Model Sample;
 *
 *		OPCODECREATE OPCC;
 *		OPCC.NbTris			= ...;
 *		OPCC.NbVerts		= ...;
 *		OPCC.Tris			= ...;
 *		OPCC.Verts			= ...;
 *		OPCC.Rules			= ...;
 *		OPCC.NoLeaf			= ...;
 *		OPCC.Quantized		= ...;
 *		OPCC.KeepOriginal	= ...;
 *		bool Status = Sample.Build(OPCC);
 *	\endcode
 *
 *	2) Create a tree collider and setup it:
 *
 *	\code
 *		AABBTreeCollider TC;
 *		TC.SetFirstContact(...);
 *		TC.SetFullBoxBoxTest(...);
 *		TC.SetFullPrimBoxTest(...);
 *		TC.SetTemporalCoherence(...);
 *	\endcode
 *
 *	3) Setup object callbacks. Geometry & topology are NOT stored in the collision system,
 *	in order to save some ram. So, when the system needs them to perform accurate intersection
 *	tests, you're requested to provide the triangle-vertices corresponding to a given face index.
 *
 *	Ex:
 *
 *	\code
 *		static void ColCallback(udword triangleindex, VertexPointers& triangle, udword user_data)
 *		{
 *			// Get back Mesh0 or Mesh1 (you also can use 2 different callbacks)
 *			Mesh* MyMesh = (Mesh*)user_data;
 *			// Get correct triangle in the app-controlled database
 *			const Triangle* Tri = MyMesh->GetTriangle(triangleindex);
 *			// Setup pointers to vertices for the collision system
 *			triangle.Vertex[0] = MyMesh->GetVertex(Tri->mVRef[0]);
 *			triangle.Vertex[1] = MyMesh->GetVertex(Tri->mVRef[1]);
 *			triangle.Vertex[2] = MyMesh->GetVertex(Tri->mVRef[2]);
 *		}
 *
 *		// Setup callbacks
 *		TC.SetCallback0(ColCallback, udword(Mesh0));
 *		TC.SetCallback1(ColCallback, udword(Mesh1));
 *	\endcode
 *
 *	Of course, you should make this callback as fast as possible. And you're also not supposed
 *	to modify the geometry *after* the collision trees have been built. The alternative was to
 *	store the geometry & topology in the collision system as well (as in RAPID) but we have found
 *	this approach to waste a lot of ram in many cases.
 *
 *	Since version 1.2 you can also use plain pointers. It's a tiny bit faster, but not as safe.
 *
 *	Ex:
 *
 *	\code
 *		TC.SetPointers0(Mesh0->GetFaces(), Mesh0->GetVerts());
 *		TC.SetPointers1(Mesh1->GetFaces(), Mesh1->GetVerts());
 *	\endcode
 *
 *	4) Perform a collision query
 *
 *	\code
 *		// Setup cache
 *		static BVTCache ColCache;
 *		ColCache.Model0 = &Model0;
 *		ColCache.Model1 = &Model1;
 *
 *		// Collision query
 *		bool IsOk = TC.Collide(ColCache, World0, World1);
 *
 *		// Get collision status => if true, objects overlap
 *		BOOL Status = TC.GetContactStatus();
 *
 *		// Number of colliding pairs and list of pairs
 *		udword NbPairs = TC.GetNbPairs();
 *		const Pair* p = TC.GetPairs()
 *	\endcode
 *
 *	5) Stats
 *
 *	\code
 *		Model0.GetUsedBytes()	= number of bytes used for this collision tree
 *		TC.GetNbBVBVTests()		= number of BV-BV overlap tests performed during last query
 *		TC.GetNbPrimPrimTests()	= number of Triangle-Triangle overlap tests performed during last query
 *		TC.GetNbBVPrimTests()	= number of Triangle-BV overlap tests performed during last query
 *	\endcode
 *
 *	\class		OPCODE_Model
 *	\author		Pierre Terdiman
 *	\version	1.2
 *	\date		March, 20, 2001
*/
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Precompiled Header
#include "stdafx.h"
#pragma hdrstop
#include "cdb_checked_alloc.h"

namespace Opcode
{
#	include "OPC_TreeBuilders.h"
} // namespace Opcode

using namespace Opcode;

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>
#include <xmmintrin.h>

// 1: the tree without leaves is written straight into its final nodes, large ones on several threads.
// 0: the generic tree is built first and converted, as before. The nodes are the same byte for byte.
int g_cdb_direct_build = 1;

namespace
{
	struct job
	{
		udword id;
		udword* primitives;
		udword count;
	};

	// The smaller child is handed over or done first, the larger one goes on in the loop: the depth of the
	// recursion stays below 32 whatever the splits are
	template<bool Checked = false, class StartJob>
	bool write_subtree(AABBNoLeafNode* linear, AABBTreeBuilder* builder,
		std::atomic<udword>& invalid_splits, job current, const StartJob& start_job, udword depth = 0)
	{
		udword id = current.id;
		udword* primitives = current.primitives;
		udword count = current.count;
		for (;;)
		{
			// This is an internal node, so at least one primitive leaf is deeper.
			if (Checked && depth >= checked_tree_max_depth - 1)
				return false;
			AABBTreeNode node;
			bool invalid = false;
			const udword pos = node.BuildOne(builder, primitives, count, invalid);
			if (Checked && (pos == 0 || pos >= count))
				return false;
			if (invalid)
				invalid_splits.fetch_add(1, std::memory_order_relaxed);

			AABBNoLeafNode& out = linear[id];
			node.GetAABB()->GetCenter(out.mAABB.mCenter);
			node.GetAABB()->GetExtents(out.mAABB.mExtents);
			const udword neg = count - pos;
			if (pos == 1)
			{
				udword PrimitiveIndex = primitives[0];
				out.mData = (PrimitiveIndex << 1) | 1;
			}
			else
				out.mData = 1 << 1; // the next node
			if (neg == 1)
			{
				udword PrimitiveIndex = primitives[pos];
				out.mData2 = (PrimitiveIndex << 1) | 1;
			}
			else
				out.mData2 = pos << 1;

			const job first = {id + 1, primitives, pos}, second = {id + pos, primitives + pos, neg};
			const job& lesser = (pos < neg) ? first : second;
			const job& larger = (pos < neg) ? second : first;
			if (lesser.count > 1 && !start_job(lesser) &&
				!write_subtree<Checked>(linear, builder, invalid_splits, lesser, start_job, Checked ? depth + 1 : 0))
				return false;
			if (larger.count < 2)
				return true;
			id = larger.id;
			primitives = larger.primitives;
			count = larger.count;
			if (Checked)
				++depth;
		}
	}

	// A node of n > 1 triangles takes the nodes [id, id + n - 1): itself, then the n_pos - 1 nodes of the first
	// child from id + 1, then those of the second from id + n_pos (_BuildNoLeafTree numbers them so). Both
	// children work on parts of the index list and of the nodes that do not overlap, so they can be made at the
	// same time; inside a node everything is done by the code of the old builder, in its order.
	struct direct_build
	{
		enum
		{
			threads_from = 256 * 1024, // triangles: below, starting threads costs more than it gives
			job_from = 16 * 1024, // triangles of a subtree that is worth handing over
		};

		AABBNoLeafNode* linear;
		AABBTreeBuilder* builder;
		std::atomic<udword> invalid_splits;
		bool shared;
		std::mutex lock;
		std::condition_variable wake;
		std::vector<job> jobs;
		udword unfinished; // jobs waiting or running

		direct_build(AABBNoLeafNode* _linear, AABBTreeBuilder* _builder) : linear(_linear), builder(_builder),
			invalid_splits(0), shared(false), unfinished(0)
		{
		}

		void push(const job& j)
		{
			{
				std::lock_guard<std::mutex> guard(lock);
				jobs.push_back(j);
				++unfinished;
			}
			wake.notify_one();
		}

		void subtree(udword id, udword* primitives, udword count)
		{
			write_subtree(linear, builder, invalid_splits, job{id, primitives, count},
				[this](const job& j)
				{
					if (!shared || j.count < job_from)
						return false;
					push(j);
					return true;
				});
		}

		void work()
		{
			std::unique_lock<std::mutex> guard(lock);
			for (;;)
			{
				if (!jobs.empty())
				{
					const job j = jobs.back();
					jobs.pop_back();
					guard.unlock();
					subtree(j.id, j.primitives, j.count);
					guard.lock();
					if (0 == --unfinished)
						wake.notify_all();
					continue;
				}
				if (!unfinished)
					return;
				wake.wait(guard);
			}
		}

		// Threads of its own, not tasks of the engine: the build runs inside a loading task, and a task that
		// waits for tasks can stop a pool whose workers all wait. They run below the normal priority, so the
		// other loading work goes first, and they end with the build.
		void run(udword* primitives, udword count)
		{
			udword helpers = 0;
			if (count >= threads_from)
			{
				helpers = std::thread::hardware_concurrency();
				helpers = helpers > 32 ? 31 : helpers ? helpers - 1 : 0;
			}
			if (!helpers)
			{
				subtree(0, primitives, count);
				return;
			}
			shared = true;
			jobs.reserve(1024);
			const unsigned int float_mode = _mm_getcsr() & ~0x3fu; // rounding and denormals as here, no old flags
			std::vector<std::thread> pool;
			push(job{0, primitives, count});
			for (udword i = 0; i < helpers; ++i)
				pool.emplace_back([this, float_mode]
				{
#if defined(_WIN32) && defined(THREAD_PRIORITY_BELOW_NORMAL) // not in the test build without windows.h
					SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
					_mm_setcsr(float_mode);
					work();
				});
			work();
			for (std::thread& t : pool)
				t.join();
		}
	};
}

OPCODECREATE::OPCODECREATE()
{
	NbTris = 0;
	NbVerts = 0;
	Tris = null;
	Verts = null;
	Rules = SPLIT_COMPLETE | SPLIT_LARGESTAXIS;
	NoLeaf = true;
	Quantized = true;
#ifdef __MESHMERIZER_H__
	CollisionHull	= false;
#endif // __MESHMERIZER_H__
	KeepOriginal = false;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/**
 *	Constructor.
 */
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
OPCODE_Model::OPCODE_Model() : mSource(null), mTree(null), mNoLeaf(false), mQuantized(false)
{
#ifdef __MESHMERIZER_H__	// Collision hulls only supported within ICE !
	mHull	= null;
#endif // __MESHMERIZER_H__
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/**
 *	Destructor.
 */
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
OPCODE_Model::~OPCODE_Model()
{
	CDELETE(mSource);
	CDELETE(mTree);
#ifdef __MESHMERIZER_H__	// Collision hulls only supported within ICE !
	CDELETE		(mHull);
#endif // __MESHMERIZER_H__
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/**
 *	Builds a collision model.
 *	\param		create		[in] model creation structure
 *	\return		true if success
 */
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
bool OPCODE_Model::Build(const OPCODECREATE& create)
{
	// 1) Checkings
	if (!create.NbTris || !create.Tris || !create.Verts) return false;

	// In this lib, we only support complete trees
	if (!(create.Rules & SPLIT_COMPLETE)) return SetIceError;
	//("OPCODE WARNING: supports complete trees only! Use SPLIT_COMPLETE.\n");

	// Check topology. If the model contains degenerate faces, collision report can be wrong in some cases.
	// e.g. it happens with the standard MAX teapot. So clean your meshes first... If you don't have a mesh cleaner
	// you can try this: www.codercorner.com/Consolidation.zip
	const IndexedTriangle* Tris = (const IndexedTriangle*)create.Tris;
	udword NbDegenerate = 0;
	for (udword i = 0; i < create.NbTris; i++)
	{
		if (Tris[i].IsDegenerate()) NbDegenerate++;
	}
	if (NbDegenerate) Log("OPCODE WARNING: found %d degenerate faces in model! Collision might report wrong results!\n",
		NbDegenerate);
	// We continue nonetheless.... 

	// 2) Build a generic AABB Tree.
	mSource = CNEW(AABBTree)();
	CHECKALLOC(mSource);

	// 2-1) Setup a builder. Our primitives here are triangles from input mesh,
	// so we use an AABBTreeOfTrianglesBuilder.....
	AABBTreeOfTrianglesBuilder TB;
	TB.mTriList = Tris;
	TB.mVerts = create.Verts;
	TB.mRules = create.Rules;
	TB.mNbPrimitives = create.NbTris;

	// The tree of the engine (no leaves, not quantized, complete): straight into the final nodes, without the
	// generic tree, which takes 2N-1 nodes more and one thread
	if (g_cdb_direct_build && create.NoLeaf && !create.Quantized && !create.KeepOriginal && (create.NbTris > 1) &&
		(TB.mLimit < 2))
	{
		CDELETE(mSource);
		const udword NbNodes = create.NbTris - 1;
		udword* Indices = CALLOC(udword, create.NbTris);
		CHECKALLOC(Indices);
		for (udword i = 0; i < create.NbTris; i++) Indices[i] = i;
		AABBNoLeafNode* Nodes = CALLOC(AABBNoLeafNode, NbNodes);
		if (!Nodes)
		{
			CFREE(Indices);
			return false;
		}
		ZeroMemory(Nodes, NbNodes * sizeof(AABBNoLeafNode));
		direct_build direct(Nodes, &TB);
		direct.run(Indices, create.NbTris);
		TB.SetCount(create.NbTris * 2 - 1);
		TB.SetNbInvalidSplits(direct.invalid_splits);
		CFREE(Indices);
		return Adopt(Nodes, NbNodes);
	}

	if (!mSource->Build(&TB)) return false;

	// 3) Create an optimized tree according to user-settings
	// 3-1) Create the correct class
	mNoLeaf = create.NoLeaf;
	mQuantized = create.Quantized;

	if (mNoLeaf)
	{
		if (mQuantized) mTree = CNEW(AABBQuantizedNoLeafTree)();
		else mTree = CNEW(AABBNoLeafTree)();
	}
	else
	{
		if (mQuantized) mTree = CNEW(AABBQuantizedTree)();
		else mTree = CNEW(AABBCollisionTree)();
	}

	// 3-2) Create optimized tree
	if (!mTree->Build(mSource)) return false;

	// 3-3) Delete generic tree if needed
	if (!create.KeepOriginal)
	{
		mSource->destroy(&TB);
		CDELETE(mSource);
	}

#ifdef __MESHMERIZER_H__
	// 4) Convex hull
	if(create.CollisionHull)
	{
		// Create hull
		mHull = CNEW(CollisionHull)();
		CHECKALLOC(mHull);

		CONVEXHULLCREATE CHC;
		CHC.NbVerts			= create.NbVerts;
		CHC.Vertices		= create.Verts;
		CHC.UnifyNormals	= true;
		CHC.ReduceVertices	= true;
		CHC.WordFaces		= false;
		mHull->Compute(CHC);
	}
#endif // __MESHMERIZER_H__
	return true;
}

bool OPCODE_Model::BuildChecked(const OPCODECREATE& create)
{
	if (mTree || mSource || create.NbTris < 2 || !create.Tris || !create.Verts ||
		!create.NoLeaf || create.Quantized || create.KeepOriginal || !(create.Rules & SPLIT_COMPLETE))
		return false;

	AABBTreeOfTrianglesBuilder builder;
	builder.mTriList = reinterpret_cast<const IndexedTriangle*>(create.Tris);
	builder.mVerts = create.Verts;
	builder.mRules = create.Rules;
	builder.mNbPrimitives = create.NbTris;
	const udword count = create.NbTris;
	const udword node_count = count - 1;
	if (count > 0x7fffffffu / 3 || count > size_t(-1) / sizeof(udword) ||
		node_count > size_t(-1) / sizeof(AABBNoLeafNode))
		return false;

	if (!g_cdb_direct_build)
	{
		const udword child_count = node_count * 2;
		if (child_count > size_t(-1) / sizeof(AABBTreeNode))
			return false;
		AABBTreeNode* children = CALLOC(AABBTreeNode, child_count);
		if (!children)
			return false;
		builder.use_checked_nodes(children, child_count);
		AABBTree source;
		AABBNoLeafTree* candidate = nullptr;
		if (source.Build(&builder))
			candidate = cdb_create_checked<AABBNoLeafTree>();
		const bool built = candidate && candidate->Build(&source);
		builder.release_checked_nodes();
		CFREE(children);
		if (!built)
		{
			CDELETE(candidate);
			return false;
		}
		mTree = candidate;
		mNoLeaf = true;
		mQuantized = false;
		return true;
	}

	// Reuse the stock splitting and layout without creating a worker or job queue.
	udword* indices = CALLOC(udword, count);
	if (!indices)
		return false;
	for (udword i = 0; i < count; ++i)
		indices[i] = i;
	AABBNoLeafNode* nodes = CALLOC(AABBNoLeafNode, node_count);
	bool built = false;
	if (nodes)
	{
		ZeroMemory(nodes, node_count * sizeof(AABBNoLeafNode));
		std::atomic<udword> invalid_splits{0};
		if (write_subtree<true>(nodes, &builder, invalid_splits, job{0, indices, count},
			[](const job&) { return false; }))
		{
			AABBNoLeafTree* candidate = cdb_create_checked<AABBNoLeafTree>();
			if (candidate)
			{
				candidate->AdoptNodes(nodes, node_count);
				mTree = candidate;
				mNoLeaf = true;
				mQuantized = false;
				built = true;
			}
		}
		if (!built)
			CFREE(nodes);
	}
	CFREE(indices);
	return built;
}

// Collision tree cache: see OPC_Model.h
bool OPCODE_Model::Adopt(AABBNoLeafNode* nodes, udword count)
{
	if (mTree || mSource || !nodes || !count) return false;

	AABBNoLeafTree* Tree = CNEW(AABBNoLeafTree)();
	CHECKALLOC(Tree);
	Tree->AdoptNodes(nodes, count);

	mNoLeaf = true;
	mQuantized = false;
	mTree = Tree;
	return true;
}
