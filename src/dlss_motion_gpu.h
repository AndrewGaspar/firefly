#pragma once
#include "dlss_motion.h"

namespace dlss::motion {
bool tracking();
void track(ID3D12CommandQueue*);
void resize();
void camera(const void*, UINT viewport, bool modern, const eyes::Frame&);
void tag(UINT type, ID3D12Resource*, UINT state, UINT w, UINT h, UINT viewport, const eyes::Frame&);
Input capture(ID3D12GraphicsCommandList*, UINT viewport, const eyes::Frame&);
void submitted(ID3D12CommandQueue*, UINT count, ID3D12CommandList* const*);
} // namespace dlss::motion
