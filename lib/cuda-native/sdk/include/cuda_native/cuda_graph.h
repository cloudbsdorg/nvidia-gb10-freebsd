/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUDA_NATIVE_CUDA_GRAPH_H_
#define CUDA_NATIVE_CUDA_GRAPH_H_

#ifndef CUDA_NATIVE_CUDA_H_
#error "include <cuda.h>, not this header"
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CUgraph_st *CUgraph;
typedef struct CUgraphNode_st *CUgraphNode;
typedef enum CUgraphNodeType_enum {
	CU_GRAPH_NODE_TYPE_EMPTY = 5
} CUgraphNodeType;

CUresult cuGraphCreate(CUgraph *graph, unsigned int flags);
CUresult cuGraphDestroy(CUgraph graph);
CUresult cuGraphAddEmptyNode(CUgraphNode *node, CUgraph graph,
    const CUgraphNode *dependencies, size_t count);
CUresult cuGraphAddDependencies(CUgraph graph, const CUgraphNode *from,
    const CUgraphNode *to, size_t count);
CUresult cuGraphRemoveDependencies(CUgraph graph, const CUgraphNode *from,
    const CUgraphNode *to, size_t count);
CUresult cuGraphGetEdges(CUgraph graph, CUgraphNode *from, CUgraphNode *to,
    size_t *count);
CUresult cuGraphGetNodes(CUgraph graph, CUgraphNode *nodes, size_t *count);
CUresult cuGraphNodeGetType(CUgraphNode node, CUgraphNodeType *type);

#ifdef __cplusplus
}
#endif
#endif /* CUDA_NATIVE_CUDA_GRAPH_H_ */
