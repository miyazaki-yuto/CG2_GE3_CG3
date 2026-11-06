#pragma once
#include "VisualScriptGraph.h"

// A document is a root graph plus its value-owned local function library. Public
// inheritance preserves the existing GetGraph()/authoring API for older callers.
class VisualScriptDocument : public VisualScriptGraph {
public:
    using VisualScriptGraph::operator=;
    VisualScriptGraph& GetMainGraph() { return *this; }
    const VisualScriptGraph& GetMainGraph() const { return *this; }
};
