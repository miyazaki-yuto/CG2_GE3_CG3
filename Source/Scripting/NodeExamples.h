#pragma once
#include "Vector3.h"
#include "VisualScriptGraph.h"

#include <string>
#include <vector>

// Small, ready-to-run examples for the nodes beginners use first. The node's tooltip shows the
// example in words, and the node's menu can place it in the graph, already connected.
namespace NodeExamples {
struct Piece {
    VisualScriptNodeType type;
    float dx = 0, dy = 0; // Where it goes, from the node the example is for.
    std::string text;     // stringValue, when the node has one to set.
    float number = 0;
    bool hasNumber = false;
    Vector3 vector{};
    bool hasVector = false;
    bool flag = false;
    bool hasFlag = false;
};
// Indices into the pieces; -1 is the node the example is for.
struct Link {
    int from, fromPin, to, toPin;
};
struct Example {
    VisualScriptNodeType type;
    std::string summary; // "例: ..." in one line.
    std::vector<Piece> pieces;
    std::vector<Link> links;
};
const std::vector<Example>& All();
const Example* Find(VisualScriptNodeType type);
// Places the example around node anchor and connects it. All or nothing: on failure the graph is
// unchanged. added receives the new node IDs. Existing links are never replaced; when one is in the
// way, that link is left out and message says so (it is empty otherwise).
bool Insert(VisualScriptGraph& graph, int anchor, std::vector<int>& added, std::string& error);
} // namespace NodeExamples
