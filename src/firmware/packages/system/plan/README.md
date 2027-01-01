# Plan

Performance tweak: optimize the audio graph traversal

This package optimizes some of the logic inside the stock Zoia firmware that
walks the cables of the patch for every audio block: instead of traversing the
wide graph data structures that lie fragmented through memory, the audio
engine's cable work now gets pumped by a compact flat list of instructions that
gets assembled from the graph every time something is changed in the patch.

Loading this package might free a few percent of DSP usage, and is mostly
helpful for larger patches with a lot of connections.
