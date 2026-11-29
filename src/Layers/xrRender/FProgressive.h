// FProgressive.h: interface for the FProgressive class.
//
//////////////////////////////////////////////////////////////////////

#ifndef FProgressiveH
#define FProgressiveH
#pragma once

#include "FVisual.h"
struct FSlideWindowItem;

class FProgressive : public Fvisual
{
protected:
	FSlideWindowItem nSWI;
	FSlideWindowItem* xSWI;
	u32 last_lod;
public:
	// RTX: the sliding windows (sw[0]: the finest LOD) of the full mesh and of the fast (position-only) mesh
	const FSlideWindowItem& rtx_swi() const { return nSWI; }
	const FSlideWindowItem* rtx_swi_fast() const { return xSWI; }
	FProgressive();
	virtual ~FProgressive();
	virtual void Render(float LOD); // LOD - Level Of Detail  [0.0f - min, 1.0f - max], -1 = Ignored
	virtual void Load(const char* N, IReader* data, u32 dwFlags);
	virtual void Copy(dxRender_Visual* pFrom);
	virtual void Release();
private:
	FProgressive(const FProgressive& other);
	void operator=(const FProgressive& other);
};

#endif
