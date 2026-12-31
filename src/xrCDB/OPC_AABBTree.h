///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/*
 *	OPCODE - Optimized Collision Detection
 *	Copyright (C) 2001 Pierre Terdiman
 *	Homepage: http://www.codercorner.com/Opcode.htm
 */
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/**
 *	Contains code for a versatile AABB tree.
 *	\file		OPC_AABBTree.h
 *	\author		Pierre Terdiman
 *	\date		March, 20, 2001
 */
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Include Guard
#ifndef __OPC_AABBTREE_H__
#define __OPC_AABBTREE_H__

class AABBTreeBuilder;

// Maximum checked tree depth, counting the root and primitive leaves.
constexpr udword checked_tree_max_depth = 128;

//! TO BE DOCUMENTED
#define IMPLEMENT_TREE(baseclass, volume)																			\
		public:																											\
		/* Constructor / Destructor */																					\
									baseclass();																		\
									~baseclass();																		\
		/* Data access */																								\
		inline_	const volume*		Get##volume()	const	{ return &mBV;			}									\
		inline_	const baseclass*	GetPos()		const	{ return mP;			}									\
		inline_	const baseclass*	GetNeg()		const	{ return mN;			}									\
																														\
		inline_	bool				IsLeaf()		const	{ return (!mP && !mN);	}									\
																														\
		/* Stats */																										\
		inline_	udword				GetNodeSize()	const	{ return SIZEOFOBJECT;	}									\
		protected:																										\
		/* Tree-independent data */																						\
		/* Following data always belong to the BV-tree, regardless of what the tree actually contains.*/				\
		/* Whatever happens we need the two children and the enclosing volume.*/										\
				volume				mBV;		/* Global bounding-volume enclosing all the node-related primitives */	\
				baseclass*			mP;																					\
				baseclass*			mN;

class OPCODE_API AABBTreeNode
{
IMPLEMENT_TREE(AABBTreeNode, AABB)
public:
	// Data access
	inline_ const udword* GetPrimitives() const { return mNodePrimitives; }
	inline_ udword GetNbPrimitives() const { return mNbPrimitives; }
	void destroy(AABBTreeBuilder* _tree);
	// One node of a complete tree without the tree: see OPC_AABBTree.cpp
	udword BuildOne(AABBTreeBuilder* builder, udword* primitives, udword nb_prims, bool& invalid_split);

protected:
	// Tree-dependent data
	udword* mNodePrimitives; //!< Node-related primitives (shortcut to a position in mIndices below)
	udword mNbPrimitives; //!< Number of primitives for this node
	// Internal methods
	udword Split(udword axis, AABBTreeBuilder* builder);
	udword Partition(AABBTreeBuilder* builder, udword& NbPos, bool& invalid_split);
	bool Subdivide(AABBTreeBuilder* builder);
	void _BuildHierarchy(AABBTreeBuilder* builder);
	bool _BuildCheckedHierarchy(AABBTreeBuilder* builder, udword depth);
};

class OPCODE_API AABBTree : public AABBTreeNode
{
public:
	// Constructor / Destructor
	AABBTree();
	~AABBTree();
	// Build
	bool Build(AABBTreeBuilder* builder);
	// Data access
	inline_ const udword* GetIndices() const { return mIndices; } //!< Catch the indices
	inline_ udword GetNbNodes() const { return mTotalNbNodes; } //!< Catch the number of nodes

	// Infos
	bool IsComplete() const;
	// Stats
	udword ComputeDepth() const;
	udword GetUsedBytes() const;
private:
	udword* mIndices; //!< Indices in the app list. Indices are reorganized during build.
	// Stats
	udword mTotalNbNodes; //!< Number of nodes in the tree.
};

#endif // __OPC_AABBTREE_H__
