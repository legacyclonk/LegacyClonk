/*
 * LegacyClonk
 *
 * Copyright (c) 1998-2000, Matthes Bender (RedWolf Design)
 * Copyright (c) 2017-2026, The LegacyClonk Team and contributors
 *
 * Distributed under the terms of the ISC license; see accompanying file
 * "COPYING" for details.
 *
 * "Clonk" is a registered trademark of Matthes Bender, used with permission.
 * See accompanying file "TRADEMARK" for details.
 *
 * To redistribute this file separately, substitute the full license texts
 * for the above references.
 */

/* a wrapper class to DirectDraw surfaces */

#include <C4Config.h>
#include <C4Group.h>
#include <C4GroupSet.h>
#include <C4Log.h>
#include <C4Surface.h>

#include <Bitmap256.h>
#include "StdApp.h"
#include <StdBitmap.h>
#include <StdGL.h>
#include <StdJpeg.h>
#include <StdPNG.h>
#include "C4ResStrTable.h"
#include <StdDDraw2.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <stdexcept>

C4Surface::C4Surface() : fIsBackground(false)
{
	Default();
}

C4Surface::C4Surface(int iWdt, int iHgt) : fIsBackground(false)
{
	Default();
	// create
	Create(iWdt, iHgt);
}

C4Surface::~C4Surface()
{
	Clear();
}

C4Surface::C4Surface(C4Surface &&other) : C4Surface{}
{
	*this = std::move(other);
}

C4Surface &C4Surface::operator=(C4Surface &&other)
{
	using std::swap;

#ifndef NDEBUG
	swap(dbg_idx, other.dbg_idx);
#endif
	swap(Wdt, other.Wdt);
	swap(Hgt, other.Hgt);
	swap(PrimarySurfaceLockPitch, other.PrimarySurfaceLockPitch);
	swap(PrimarySurfaceLockBits, other.PrimarySurfaceLockBits);
	swap(ClipX, other.ClipX);
	swap(ClipY, other.ClipY);
	swap(ClipX2, other.ClipX2);
	swap(ClipY2, other.ClipY2);
	swap(Locked, other.Locked);
	swap(fPrimary, other.fPrimary);
	swap(ppTex, other.ppTex);
	swap(pMainSfc, other.pMainSfc);
	swap(ClrByOwnerClr, other.ClrByOwnerClr);
	swap(iTexSize, other.iTexSize);
	swap(iTexX, other.iTexX);
	swap(iTexY, other.iTexY);
#ifndef USE_CONSOLE
	swap(Format, other.Format);
#endif
	swap(fIsBackground, other.fIsBackground);

	return *this;
}

void C4Surface::Default()
{
	Wdt = Hgt = 0;
	PrimarySurfaceLockPitch = 0; PrimarySurfaceLockBits = nullptr;
	ClipX = ClipY = ClipX2 = ClipY2 = 0;
	Locked = 0;
	fPrimary = false;
	ppTex = nullptr;
	pMainSfc = nullptr;
	ClrByOwnerClr = 0;
	iTexSize = iTexX = iTexY = 0;
	fIsRenderTarget = false;
	fIsBackground = false;
#ifndef NDEBUG
	dbg_idx = nullptr;
#endif
}

void C4Surface::Clear()
{
	// Undo all locks
	while (Locked) Unlock();
	// release surface
	FreeTextures();
	ppTex = nullptr;
#ifndef NDEBUG
	delete dbg_idx;
	dbg_idx = nullptr;
#endif
}

bool C4Surface::IsRenderTarget()
{
	// primary is always OK...
	return fPrimary;
}

void C4Surface::NoClip()
{
	ClipX = 0; ClipY = 0; ClipX2 = Wdt - 1; ClipY2 = Hgt - 1;
}

void C4Surface::Clip(int iX, int iY, int iX2, int iY2)
{
	ClipX  = BoundBy(iX,  0, Wdt - 1); ClipY  = BoundBy(iY,  0, Hgt - 1);
	ClipX2 = BoundBy(iX2, 0, Wdt - 1); ClipY2 = BoundBy(iY2, 0, Hgt - 1);
}

bool C4Surface::Create(int iWdt, int iHgt, bool fOwnPal, bool fIsRenderTarget)
{
	Clear(); Default();
	// check size
	if (!iWdt || !iHgt) return false;
	Wdt = iWdt; Hgt = iHgt;
	// create texture: check gfx system
	if (!lpDDraw) return false;
	if (!lpDDraw->DeviceReady()) return false;

	// store color format that will be used
#ifndef USE_CONSOLE
	if (pGL)
		Format = pGL->sfcFmt;
	else
#endif
		/* nothing to do */;
	this->fIsRenderTarget = fIsRenderTarget;
	// create textures
	if (!CreateTextures()) { Clear(); return false; }
	// update clipping
	NoClip();
	// success
	return true;
}

bool C4Surface::CreateTextures()
{
	// free previous
	FreeTextures();
	// get max texture size
	int iMaxTexSize = 4096;
#ifndef USE_CONSOLE
	if (pGL)
	{
		GLint iMaxTexSize2 = 0;
		glGetIntegerv(GL_MAX_TEXTURE_SIZE, &iMaxTexSize2);
		if (iMaxTexSize2 > 0) if (iMaxTexSize2 < iMaxTexSize) iMaxTexSize = iMaxTexSize2;
	}
	else
#endif
		/* keep standard texture size */;
	// get needed tex size - begin with smaller value of wdt/hgt, so there won't be too much space wasted
	int iNeedSize = (std::min)(Wdt, Hgt);
	int n = 0;
	while ((1 << ++n) < iNeedSize)
	{
	}
	iNeedSize = 1 << n;
	// adjust to available texture size
	iTexSize = (std::min)(iNeedSize, iMaxTexSize);
	// get the number of textures needed for this size
	iTexX = (Wdt - 1) / iTexSize + 1;
	iTexY = (Hgt - 1) / iTexSize + 1;
	// get mem for texture array
	ppTex = new C4TexRef *[iTexX * iTexY]{};
	// cvan't be render target if it's not a single surface
	if (!IsSingleSurface()) fIsRenderTarget = false;
	// create textures
	C4TexRef **ppCTex = ppTex;
	for (int i = iTexX * iTexY; i; --i, ++ppCTex)
	{
		// regular textures or if last texture fits exactly into the space by Wdt or Hgt
		if (i - 1 || !(Wdt % iTexSize) || !(Hgt % iTexSize))
			*ppCTex = new C4TexRef(iTexSize, fIsRenderTarget);
		else
		{
			// last texture might be smaller
			iNeedSize = (std::max)(Wdt % iTexSize, Hgt % iTexSize);
			int n = 0;
			while ((1 << ++n) < iNeedSize)
			{
			}
			iNeedSize = 1 << n;
			*ppCTex = new C4TexRef(iNeedSize, fIsRenderTarget);
		}
		if (fIsBackground && ppCTex)(*ppCTex)->FillBlack();
	}
#ifndef NDEBUG
	static int dbg_counter = 0;
	dbg_idx = new int;
	*dbg_idx = dbg_counter++;
#endif
	// success
	return true;
}

void C4Surface::FreeTextures()
{
	if (ppTex)
	{
		// clear all textures
		C4TexRef **ppTx = ppTex;
		for (int i = 0; i < iTexX * iTexY; ++i, ++ppTx)
			delete *ppTx;
		// clear texture list
		delete[] ppTex;
		ppTex = nullptr;
	}
}

#define RANGE 255
#define HLSMAX RANGE
#define RGBMAX 255

bool ClrByOwner(uint32_t &dwClr) // new style, based on Microsoft Knowledge Base Article - 29240
{
	int H, L, S;
	uint16_t R, G, B;
	uint8_t cMax, cMin;
	uint16_t Rdelta, Gdelta, Bdelta;
	// get RGB (from BGR...?)
	R = GetBValue(dwClr);
	G = GetGValue(dwClr);
	B = GetRValue(dwClr);
	// calculate lightness
	cMax = std::max<int>(std::max<int>(R, G), B);
	cMin = std::min<int>(std::min<int>(R, G), B);
	L = (((cMax + cMin) * HLSMAX) + RGBMAX) / (2 * RGBMAX);
	// achromatic case
	if (cMax == cMin)
	{
		S = 0;
		H = (HLSMAX * 2 / 3);
	}
	// chromatic case
	else
	{
		// saturation
		if (L <= (HLSMAX / 2))
			S = (((cMax - cMin) * HLSMAX) + ((cMax + cMin) / 2)) / (cMax + cMin);
		else
			S = (((cMax - cMin) * HLSMAX) + ((2 * RGBMAX - cMax - cMin) / 2))
			/ (2 * RGBMAX - cMax - cMin);
		// hue
		Rdelta = (((cMax - R) * (HLSMAX / 6)) + ((cMax - cMin) / 2)) / (cMax - cMin);
		Gdelta = (((cMax - G) * (HLSMAX / 6)) + ((cMax - cMin) / 2)) / (cMax - cMin);
		Bdelta = (((cMax - B) * (HLSMAX / 6)) + ((cMax - cMin) / 2)) / (cMax - cMin);
		if (R == cMax)
			H = Bdelta - Gdelta;
		else if (G == cMax)
			H = (HLSMAX / 3) + Rdelta - Bdelta;
		else
			H = ((2 * HLSMAX) / 3) + Gdelta - Rdelta;
		if (H < 0)
			H += HLSMAX;
		if (H > HLSMAX)
			H -= HLSMAX;
	}
	// Not blue
	if (!(Inside(H, 145, 175) && (S > 100))) return false;
	// It's blue: make it gray
	uint8_t b = GetRValue(dwClr);
	dwClr = RGB(b, b, b) | (dwClr & 0xff000000);
	return true;
}

bool C4Surface::CreateColorByOwner(C4Surface *pBySurface)
{
	// safety
	if (!pBySurface) return false;
	if (!pBySurface->ppTex) return false;
	// create in same size
	if (!Create(pBySurface->Wdt, pBySurface->Hgt, false)) return false;
	// set main surface
	pMainSfc = pBySurface;
	// lock it
	if (!pMainSfc->Lock()) return false;
	if (!Lock()) { pMainSfc->Unlock(); return false; }
	// set ColorByOwner-pixels
	for (int iY = 0; iY < Hgt; ++iY)
		for (int iX = 0; iX < Wdt; ++iX)
		{
			// get pixel
			uint32_t dwPix = pMainSfc->GetPixDw(iX, iY, false);
			// is it a ClrByOwner-px?
			if (!ClrByOwner(dwPix)) continue;
			// set in this surface
			SetPixDw(iX, iY, dwPix);
			// clear in the other
			pMainSfc->SetPixDw(iX, iY, 0xffffffff);
		}
	// unlock
	Unlock();
	pMainSfc->Unlock();
	// success
	return true;
}

bool C4Surface::SetAsClrByOwnerOf(C4Surface *pOfSurface)
{
	// safety
	if (!pOfSurface) return false;
	if (Wdt != pOfSurface->Wdt || Hgt != pOfSurface->Hgt)
		return false;
	// set main surface
	pMainSfc = pOfSurface;
	// success
	return true;
}

bool C4Surface::AttachSfc(void *sfcSurface)
{
	Clear(); Default();
	fPrimary = true;
	if (lpDDraw && lpDDraw->pApp)
	{
		// use application size
		Wdt = lpDDraw->pApp->ScreenWidth();
		Hgt = lpDDraw->pApp->ScreenHeight();
	}
	// reset clipping
	NoClip();
	return true;
}

bool C4Surface::Read(C4Group &hGroup, bool fOwnPal)
{
	int lcnt, iLineRest;
	CBitmap256Info BitmapInfo;
	// read bmpinfo-header
	if (!hGroup.Read(&BitmapInfo, sizeof(CBitmapInfo))) return false;
	// is it 8bpp?
	if (BitmapInfo.Info.biBitCount == 8)
	{
		if (!hGroup.Read((reinterpret_cast<uint8_t *>(&BitmapInfo)) + sizeof(CBitmapInfo),
			(std::min)(sizeof(BitmapInfo) - sizeof(CBitmapInfo), sizeof(BitmapInfo) - sizeof(CBitmapInfo) + BitmapInfo.FileBitsOffset())))
			return false;
		if (!hGroup.Advance(BitmapInfo.FileBitsOffset())) return false;
	}
	else
	{
		// read 24bpp
		if (BitmapInfo.Info.biBitCount != 24) return false;
		if (!hGroup.Advance((static_cast<CBitmapInfo>(BitmapInfo)).FileBitsOffset())) return false;
	}

	// Create and lock surface
	if (!Create(BitmapInfo.Info.biWidth, BitmapInfo.Info.biHeight, fOwnPal)) return false;
	if (!Lock()) { Clear(); return false; }

	// create line buffer
	int iBufSize = DWordAligned(BitmapInfo.Info.biWidth * BitmapInfo.Info.biBitCount / 8);
	uint8_t *pBuf = new uint8_t[iBufSize];
	// Read lines
	iLineRest = DWordAligned(BitmapInfo.Info.biWidth) - BitmapInfo.Info.biWidth;
	for (lcnt = Hgt - 1; lcnt >= 0; lcnt--)
	{
		if (!hGroup.Read(pBuf, iBufSize))
		{
			Clear(); delete[] pBuf; return false;
		}
		uint8_t *pPix = pBuf;
		for (int x = 0; x < BitmapInfo.Info.biWidth; ++x)
			switch (BitmapInfo.Info.biBitCount)
			{
			case 8:
				if (fOwnPal)
					SetPixDw(x, lcnt, C4RGB(
						BitmapInfo.Colors[*pPix].rgbRed,
						BitmapInfo.Colors[*pPix].rgbGreen,
						BitmapInfo.Colors[*pPix].rgbBlue));
				else
					SetPix(x, lcnt, *pPix);
				++pPix;
				break;
			case 24:
				SetPixDw(x, lcnt, C4RGB(pPix[0], pPix[1], pPix[2]));
				pPix += 3;
				break;
			}
	}
	// free buffer again
	delete[] pBuf;

	Unlock();

	return true;
}

bool C4Surface::SavePNG(const char *szFilename, bool fSaveAlpha, bool fApplyGamma, bool fSaveOverlayOnly, float scale)
{
	const auto bmp = CloneToBitmap(fSaveAlpha, fApplyGamma, fSaveOverlayOnly, scale);
	if (!bmp)
	{
		return false;
	}

	// Save bitmap to PNG file
	try
	{
		CPNGFile{szFilename, bmp->GetWidth(), bmp->GetHeight(), fSaveAlpha}.Encode(bmp->GetBytes());
	}
	catch (const std::runtime_error &)
	{
		return false;
	}

	return true;
}

std::optional<StdBitmap> C4Surface::CloneToBitmap(const bool withAlpha, bool applyGamma, const bool overlayOnly, const float scale)
{
	// Lock - WARNING - maybe locking primary surface here...
	if (!Lock())
	{
		return std::nullopt;
	}

	if (lpDDraw->Gamma.GetSize() == 0)
	{
		applyGamma = false;
	}

	const auto realWdt = static_cast<int>(std::ceilf(Wdt * scale));
	const auto realHgt = static_cast<int>(std::ceilf(Hgt * scale));

	// Create bitmap
	std::optional<StdBitmap> result{std::in_place, static_cast<std::uint32_t>(realWdt), static_cast<std::uint32_t>(realHgt), withAlpha};

	// reset overlay if desired
	C4Surface *mainSfcBackup{};
	if (overlayOnly)
	{
		mainSfcBackup = pMainSfc;
		pMainSfc = nullptr;
	}

#ifndef USE_CONSOLE
	if (fPrimary && pGL)
	{
		// Take shortcut. FIXME: Check Endian
		// Read the whole frame at once: one glReadPixels call per row stalls the GPU pipeline per row,
		// which takes seconds on high-resolution (e.g. Retina) screens.
		GLint oldPackAlignment;
		glGetIntegerv(GL_PACK_ALIGNMENT, &oldPackAlignment);
		glPixelStorei(GL_PACK_ALIGNMENT, 1);
		glReadPixels(0, 0, realWdt, realHgt, withAlpha ? GL_BGRA : GL_BGR, GL_UNSIGNED_BYTE, result->GetBytes());
		glPixelStorei(GL_PACK_ALIGNMENT, oldPackAlignment);

		// OpenGL rows are bottom-up; flip them
		const std::size_t rowSize{static_cast<std::size_t>(realWdt) * (withAlpha ? 4 : 3)};
		auto *const bytes = static_cast<std::uint8_t *>(result->GetBytes());
		for (int y = 0; y < realHgt / 2; ++y)
		{
			std::swap_ranges(bytes + y * rowSize, bytes + (y + 1) * rowSize, bytes + (realHgt - 1 - y) * rowSize);
		}
	}
	else
#endif
	{
		// write pixel values
		for (int y = 0; y < realHgt; ++y)
		{
			for (int x = 0; x < realWdt; ++x)
			{
				std::uint32_t dwClr = GetPixDw(x, y, false, scale);
				if (applyGamma)
				{
					dwClr = lpDDraw->Gamma.ApplyTo(dwClr);
				}
				result->SetPixel(x, y, dwClr);
			}
		}
	}

	// reset overlay
	if (overlayOnly)
	{
		pMainSfc = mainSfcBackup;
	}

	// Unlock
	Unlock();

	return result;
}

bool C4Surface::Wipe()
{
	if (!ppTex) return false;
	// simply clear it (currently slow...)
	if (!Lock()) return false;
	for (int i = 0; i < Wdt * Hgt; ++i)
		if (!fIsBackground)
			SetPix(i % Wdt, i / Wdt, 0);
		else
			SetPixDw(i % Wdt, i / Wdt, 0x00000000);
	Unlock();
	// success
	return true;
}

bool C4Surface::GetSurfaceSize(int &irX, int &irY)
{
	// simply assign stored values
	irX = Wdt;
	irY = Hgt;
	// success
	return true;
}

bool C4Surface::Lock()
{
	// lock main sfc
	if (pMainSfc) if (!pMainSfc->Lock()) return false;
	// not yet locked?
	if (!Locked)
	{
		if (fPrimary)
		{
			// OpenGL:
			// cannot really lock primary surface, but Get/SetPix will emulate it
		}
		else
		{
			if (!ppTex) return false;
			// lock texture
			// textures will be locked when needed
		}
	}
	// count lock
	Locked++; return true;
}

bool C4Surface::LockForUpdate(const C4Rect rect)
{
	// texture present?
	if (!ppTex) return false;

	// clip
	const auto right = rect.x + rect.Wdt;
	const auto bottom = rect.y + rect.Hgt;
	if (rect.x < 0 || rect.y < 0 || right > iTexX * iTexSize || bottom > iTexY * iTexSize)
	{
		return false;
	}

	++Locked;
	for (auto tileY = rect.y / iTexSize; ; ++tileY)
	{
		const auto tileTop = tileY * iTexSize;
		C4Rect subRect;
		subRect.y = std::max<decltype(subRect.y)>(rect.y - tileTop, 0);
		subRect.Hgt = std::min<decltype(subRect.Hgt)>(bottom - tileTop, iTexSize) - subRect.y;
		for (auto tileX = rect.x / iTexSize; ; ++tileX)
		{
			// get texture by pos
			auto &texRef = *ppTex[tileY * iTexX + tileX];

			const auto tileLeft = tileX * iTexSize;
			subRect.x = std::max<decltype(subRect.x)>(rect.x - tileLeft, 0);
			subRect.Wdt = std::min<decltype(subRect.Wdt)>(right - tileLeft, iTexSize) - subRect.x;

			if (!texRef.LockForUpdate(subRect))
			{
				Unlock();
				return false;
			}

			if (tileLeft + iTexSize >= right)
				break;
		}

		if (tileTop + iTexSize >= bottom)
			break;
	}

	return true;
}

bool C4Surface::Unlock(bool noUpload)
{
	// unlock main sfc
	if (pMainSfc) pMainSfc->Unlock(noUpload);
	// locked?
	if (!Locked) return false;
	// decrease lock counter; check if zeroed
	Locked--;
	if (!Locked)
	{
		// zeroed: unlock
		if (fPrimary)
		{
			{
				// emulated primary locks in OpenGL
				delete[] static_cast<unsigned char *>(PrimarySurfaceLockBits);
				PrimarySurfaceLockBits = nullptr;
				return true;
			}
		}
		else
		{
			// non-primary unlock: unlock all texture surfaces (if locked)
			C4TexRef **ppTx = ppTex;
			for (int i = 0; i < iTexX * iTexY; ++i, ++ppTx)
				(*ppTx)->Unlock(noUpload);
		}
	}
	return true;
}

bool C4Surface::GetTexAt(C4TexRef **ppTexRef, int &rX, int &rY)
{
	// texture present?
	if (!ppTex) return false;
	// get pos
	int iX = rX / iTexSize;
	int iY = rY / iTexSize;
	// clip
	if (iX < 0 || iY < 0 || iX >= iTexX || iY >= iTexY) return false;
	// get texture by pos
	*ppTexRef = *(ppTex + iY * iTexX + iX);
	// adjust pos
	rX -= iX * iTexSize;
	rY -= iY * iTexSize;
	// success
	return true;
}

bool C4Surface::GetLockTexAt(C4TexRef **ppTexRef, int &rX, int &rY)
{
	// texture present?
	if (!GetTexAt(ppTexRef, rX, rY)) return false;
	// Already partially locked
	if ((*ppTexRef)->texLock.pBits)
	{
		// But not for the requested pixel
		const auto &r = (*ppTexRef)->LockSize;
		if (r.x > rX || r.y > rY || r.x + r.Wdt < rX || r.y + r.Hgt < rY)
			// Unlock, then relock the whole thing
			(*ppTexRef)->Unlock();
		else return true;
	}
	// ensure it's locked
	if (!(*ppTexRef)->Lock()) return false;
	// success
	return true;
}

bool C4Surface::SetPix(int iX, int iY, uint8_t byCol)
{
	return SetPixDw(iX, iY, lpDDrawPal->GetClr(byCol));
}

uint32_t C4Surface::GetPixDw(int iX, int iY, bool fApplyModulation, float scale)
{
	uint8_t *pBuf; int iPitch;
	// backup pos
	int iX2 = iX; int iY2 = iY;
	// primary?
	if (fPrimary)
	{
#ifndef USE_CONSOLE
		// OpenGL?
		if (pGL) [[likely]]
		{
			int hgt = static_cast<int32_t>(ceilf(Hgt * scale));
			if (!PrimarySurfaceLockBits)
			{
				int wdt = static_cast<int32_t>(ceilf(Wdt * scale));
				wdt = ((wdt + 3) / 4) * 4; // round up to the next multiple of 4
				PrimarySurfaceLockBits = new unsigned char[wdt * hgt * 3];
				glReadPixels(0, 0, wdt, hgt, GL_BGR, GL_UNSIGNED_BYTE, PrimarySurfaceLockBits);
				PrimarySurfaceLockPitch = wdt * 3;
			}
			return *reinterpret_cast<uint32_t *>(PrimarySurfaceLockBits + (hgt - iY - 1) * PrimarySurfaceLockPitch + iX * 3);
		}
		else
		{
			std::abort();
		}
#endif
	}
	else
	{
		// get+lock affected texture
		if (!ppTex) return 0;
		C4TexRef *pTexRef;
		if (!GetLockTexAt(&pTexRef, iX, iY)) return 0;
		pBuf = reinterpret_cast<uint8_t *>(pTexRef->texLock.pBits);
		iPitch = pTexRef->texLock.Pitch;
	}
	// get pix of surface
	uint32_t dwPix = *reinterpret_cast<uint32_t *>(pBuf + iY * iPitch + iX * 4);
	// this is a ColorByOwner-surface?
	if (pMainSfc)
	{
		uint8_t byAlpha = uint8_t(dwPix >> 24);
		// pix is fully transparent?
		if (byAlpha == 0xff)
			// then get the main surfaces's pixel
			dwPix = pMainSfc->GetPixDw(iX2, iY2, fApplyModulation);
		else
		{
			// otherwise, it's a ColorByOwner-pixel: adjust the color
			if (fApplyModulation)
			{
				if (lpDDraw->dwBlitMode & C4GFXBLIT_CLRSFC_MOD2)
					ModulateClrMOD2(dwPix, ClrByOwnerClr);
				else
					ModulateClr(dwPix, ClrByOwnerClr);
				if (lpDDraw->BlitModulated && !(lpDDraw->dwBlitMode & C4GFXBLIT_CLRSFC_OWNCLR))
					ModulateClr(dwPix, lpDDraw->BlitModulateClr);
			}
			else
				ModulateClr(dwPix, ClrByOwnerClr);
			// does it contain transparency? then blit on main sfc
			if (byAlpha)
			{
				uint32_t dwMainPix = pMainSfc->GetPixDw(iX2, iY2, fApplyModulation);
				BltAlpha(dwMainPix, dwPix); dwPix = dwMainPix;
			}
		}
	}
	else
	{
		// single main surface
		// apply color modulation if desired
		if (fApplyModulation && lpDDraw->BlitModulated)
		{
			if (lpDDraw->dwBlitMode & C4GFXBLIT_MOD2)
				ModulateClrMOD2(dwPix, lpDDraw->BlitModulateClr);
			else
				ModulateClr(dwPix, lpDDraw->BlitModulateClr);
		}
	}
	// return pixel value
	return dwPix;
}

bool C4Surface::IsPixTransparent(int iX, int iY)
{
	// get pixel value
	uint32_t dwPix = GetPixDw(iX, iY, false);
	// get alpha value
	return (dwPix >> 24) >= 128;
}

bool C4Surface::SetPixDw(int iX, int iY, uint32_t dwClr)
{
	// clip
	if ((iX < ClipX) || (iX > ClipX2) || (iY < ClipY) || (iY > ClipY2)) return true;
	// get+lock affected texture
	if (!ppTex) return false;
	// if color is fully transparent, ensure it's black
	if (dwClr >> 24 == 0xff) dwClr = 0xff000000;
	C4TexRef *pTexRef;
	if (!GetLockTexAt(&pTexRef, iX, iY)) return false;
	// ...and set in actual surface
	pTexRef->SetPix(iX, iY, dwClr);
	// success
	return true;
}

bool C4Surface::BltPix(int iX, int iY, C4Surface *sfcSource, int iSrcX, int iSrcY, bool fTransparency)
{
	// lock target
	C4TexRef *pTexRef;
	if (!GetLockTexAt(&pTexRef, iX, iY)) return false;

	uint32_t *pPix = reinterpret_cast<uint32_t *>(reinterpret_cast<uint8_t *>(pTexRef->texLock.pBits) + iY * pTexRef->texLock.Pitch + iX * 4);
	// get source pix as dword
	uint32_t srcPix = sfcSource->GetPixDw(iSrcX, iSrcY, true);
	// merge
	if (!fTransparency)
	{
		// set it
		*pPix = srcPix;
	}
	else
	{
		if (lpDDraw->dwBlitMode & C4GFXBLIT_ADDITIVE)
			BltAlphaAdd(*pPix, srcPix);
		else
			BltAlpha(*pPix, srcPix);
	}
	// done
	return true;
}

void C4Surface::ClearBoxDw(int iX, int iY, int iWdt, int iHgt)
{
	// lock
	if (!Locked) return;
	// clip to target size
	if (iX < 0) { iWdt += iX; iX = 0; }
	if (iY < 0) { iHgt += iY; iY = 0; }
	int iOver;
	iOver = Wdt - (iX + iWdt); if (iOver < 0) iWdt += iOver;
	iOver = Hgt - (iY + iHgt); if (iOver < 0) iHgt += iOver;
	// get textures involved
	int iTexX1 = iX / iTexSize;
	int iTexY1 = iY / iTexSize;
	int iTexX2 = (std::min)((iX + iWdt - 1) / iTexSize + 1, iTexX);
	int iTexY2 = (std::min)((iY + iHgt - 1) / iTexSize + 1, iTexY);
	// clear basesfc?
	bool fBaseSfc = false;
	if (pMainSfc) if (pMainSfc->ppTex) fBaseSfc = true;
	// clear all these textures
	for (int y = iTexY1; y < iTexY2; ++y)
	{
		for (int x = iTexX1; x < iTexX2; ++x)
		{
			C4TexRef *pTex = *(ppTex + y * iTexX + x);
			// get current offset in texture
			int iBlitX = iTexSize * x;
			int iBlitY = iTexSize * y;
			// get clearing bounds in texture
			C4Rect rtClear;
			rtClear.x = std::max(iX - iBlitX, 0);
			rtClear.y = std::max(iY - iBlitY, 0);
			rtClear.Wdt = std::min(iX + iWdt - iBlitX, iTexSize) - rtClear.x;
			rtClear.Hgt = std::min(iY + iHgt - iBlitY, iTexSize) - rtClear.y;
			// is there a base-surface to be cleared first?
			if (fBaseSfc)
			{
				// then get this surface as same offset as from other surface
				// assuming this is only valid as long as there's no texture management,
				// organizing partially used textures together!
				C4TexRef *pBaseTex = *(pMainSfc->ppTex + y * iTexX + x);
				pBaseTex->ClearRect(rtClear);
			}
			// clear this texture
			pTex->ClearRect(rtClear);
		}
	}
}

bool C4Surface::CopyBytes(uint8_t *pImageData)
{
	// copy image data directly into textures
	C4TexRef **ppCurrTex = ppTex, *pTex = *ppTex;
	int iSrcPitch = Wdt * 4; int iLineTotal = 0;
	for (int iY = 0; iY < iTexY; ++iY)
	{
		uint8_t *pSource = pImageData + iSrcPitch * iLineTotal;
		int iLastHeight = pTex->iSize; int iXImgPos = 0;
		for (int iX = 0; iX < iTexX; ++iX)
		{
			pTex = *ppCurrTex++;
			if (!pTex->Lock()) return false;
			uint8_t *pTarget = reinterpret_cast<uint8_t *>(pTex->texLock.pBits);
			int iCpyNum = (std::min)(pTex->iSize, Wdt - iXImgPos) * 4;
			int iYMax = (std::min)(pTex->iSize, Hgt - iLineTotal);
			for (int iLine = 0; iLine < iYMax; ++iLine)
			{
				memcpy(pTarget, pSource, iCpyNum);
				pSource += iSrcPitch;
				pTarget += pTex->iSize * 4;
			}
			pSource += iCpyNum - iSrcPitch * iYMax;
			iXImgPos += pTex->iSize;
		}
		iLineTotal += iLastHeight;
	}
	return true;
}

bool C4Surface::LoadAny(C4Group &hGroup, const char *szName, bool fOwnPal, bool fNoErrIfNotFound)
{
	// Entry name
	char szFilename[_MAX_FNAME + 1];
	SCopy(szName, szFilename, _MAX_FNAME);
	char *szExt = GetExtension(szFilename);
	if (!*szExt)
	{
		// no extension: Default to extension that is found as file in group
		const char *const extensions[] = { "png", "bmp", "jpeg", "jpg", nullptr };
		int i = 0; const char *szExt;
		while ((szExt = extensions[i++]))
		{
			EnforceExtension(szFilename, szExt);
			if (hGroup.FindEntry(szFilename)) break;
		}
	}
	// Load surface
	return Load(hGroup, szFilename, fOwnPal, fNoErrIfNotFound);
}

bool C4Surface::LoadAny(C4GroupSet &hGroupset, const char *szName, bool fOwnPal, bool fNoErrIfNotFound)
{
	// Entry name
	char szFilename[_MAX_FNAME + 1];
	SCopy(szName, szFilename, _MAX_FNAME);
	char *szExt = GetExtension(szFilename);
	C4Group *pGroup{nullptr};
	if (!*szExt)
	{
		// no extension: Default to extension that is found as file in group
		const char *const extensions[] = { "png", "bmp", "jpeg", "jpg", nullptr };
		int i = 0; const char *szExt;
		while ((szExt = extensions[i++]))
		{
			EnforceExtension(szFilename, szExt);
			pGroup = hGroupset.FindEntry(szFilename);
			if (pGroup) break;
		}
	}
	if (!pGroup) return false;
	// Load surface
	return Load(*pGroup, szFilename, fOwnPal, fNoErrIfNotFound);
}

bool C4Surface::Load(C4Group &hGroup, const char *szFilename, bool fOwnPal, bool fNoErrIfNotFound)
{
	if (!hGroup.AccessEntry(szFilename))
	{
		// file not found
		if (!fNoErrIfNotFound) LogNTr(spdlog::level::err, "{}: {}" DirSep "{}", LoadResStr(C4ResStrTableKey::IDS_PRC_FILENOTFOUND), hGroup.GetFullName().getData(), szFilename);
		return false;
	}
	// determine file type by file extension and load accordingly
	bool fSuccess;
	if (SEqualNoCase(GetExtension(szFilename), "png"))
		fSuccess = !!ReadPNG(hGroup);
	else if (SEqualNoCase(GetExtension(szFilename), "jpeg")
		|| SEqualNoCase(GetExtension(szFilename), "jpg"))
		fSuccess = ReadJPEG(hGroup);
	else
		fSuccess = !!Read(hGroup, fOwnPal);
	// loading error? log!
	if (!fSuccess)
		LogNTr(spdlog::level::err, "{}: {}" DirSep "{}", LoadResStr(C4ResStrTableKey::IDS_ERR_NOFILE), hGroup.GetFullName().getData(), szFilename);
	// done, success
	return fSuccess;
}

bool C4Surface::ReadPNG(C4Group &hGroup)
{
	// create mem block
	int iSize = hGroup.AccessedEntrySize();
	std::unique_ptr<uint8_t[]> pData(new uint8_t[iSize]);
	// load file into mem
	hGroup.Read(pData.get(), iSize);
	// load as png file
	std::unique_ptr<StdBitmap> bmp;
	std::uint32_t width, height; bool useAlpha;
	try
	{
		CPNGFile png(pData.get(), iSize);
		width = png.Width(); height = png.Height(), useAlpha = png.UsesAlpha();
		bmp.reset(new StdBitmap(width, height, useAlpha));
		png.Decode(bmp->GetBytes());
	}
	catch (const std::runtime_error &e)
	{
		LogNTr(spdlog::level::err, "Could not create surface from PNG file: {}", e.what());
		bmp.reset();
	}
	// free file data
	pData.reset();
	// abort if loading wasn't successful
	if (!bmp) return false;
	// create surface(s) - do not create an 8bit-buffer!
	if (!Create(width, height)) return false;
	// lock for writing data
	if (!Lock()) return false;
	if (!ppTex)
	{
		Unlock();
		return false;
	}
	// write pixels
	for (int tY = 0; tY * iTexSize < Hgt; ++tY) for (int tX = 0; tX * iTexSize < Wdt; ++tX)
	{
		assert(tX >= 0 && tY >= 0 && tX < iTexX && tY < iTexY);
		// Get Texture and lock it
		C4TexRef *pTexRef = *(ppTex + tY * iTexX + tX);
		if (!pTexRef->Lock()) continue;
		// At the edges, not the whole texture is used
		int maxY = (std::min)(iTexSize, Hgt - tY * iTexSize), maxX = (std::min)(iTexSize, Wdt - tX * iTexSize);
		for (int iY = 0; iY < maxY; ++iY)
		{
			// The global, not texture-relative position
			int rY = iY + tY * iTexSize;
#ifndef __BIG_ENDIAN__
			if (useAlpha)
			{
				// Optimize the easy case of a png in the same format as the display
				// 32 bit
				uint32_t *pPix = reinterpret_cast<uint32_t *>((reinterpret_cast<char *>(pTexRef->texLock.pBits)) + iY * pTexRef->texLock.Pitch);
				memcpy(pPix, static_cast<const std::uint32_t *>(bmp->GetPixelAddr32(0, rY)) +
					tX * iTexSize, maxX * 4);
				int iX = maxX;
				while (iX--) { if (reinterpret_cast<uint8_t *>(pPix)[3] == 0xff) *pPix = 0xff000000; ++pPix; }
			}
			else
#endif
			{
				// Loop through every pixel and convert
				for (int iX = 0; iX < maxX; ++iX)
				{
					uint32_t dwCol = bmp->GetPixel(iX + tX * iTexSize, rY);
					// if color is fully transparent, ensure it's black
					if (dwCol >> 24 == 0xff) dwCol = 0xff000000;
					// set pix in surface
					uint32_t *pPix = reinterpret_cast<uint32_t *>((reinterpret_cast<char *>(pTexRef->texLock.pBits)) + iY * pTexRef->texLock.Pitch + iX * 4);
					*pPix = dwCol;
				}
			}
		}
		pTexRef->Unlock();
	}
	// unlock
	Unlock();
	// Success
	return true;
}

bool C4Surface::SavePNG(C4Group &hGroup, const char *szFilename, bool fSaveAlpha, bool fApplyGamma, bool fSaveOverlayOnly)
{
	// Using temporary file at C4Group temp path
	char szTemp[_MAX_PATH + 1];
	SCopy(C4Group_GetTempPath(), szTemp);
	SAppend(GetFilename(szFilename), szTemp);
	MakeTempFilename(szTemp);
	// Save to temporary file
	if (!SavePNG(szTemp, fSaveAlpha, fApplyGamma, fSaveOverlayOnly)) return false;
	// Move temp file to group
	if (!hGroup.Move(szTemp, GetFilename(szFilename))) return false;
	// Success
	return true;
}

bool C4Surface::Copy(C4Surface &fromSfc)
{
	// Clear anything old
	Clear();
	// Default to other surface's color depth
	Default();
	// Create surface
	if (!Create(fromSfc.Wdt, fromSfc.Hgt)) return false;
	// Blit copy
	if (!lpDDraw->BlitSurface(&fromSfc, this, 0, 0, false))
	{
		Clear(); return false;
	}
	// Success
	return true;
}

bool C4Surface::ReadJPEG(C4Group &hGroup)
{
	// create mem block
	size_t size = hGroup.AccessedEntrySize();
	unsigned char *pData = new unsigned char[size];
	// load file into mem
	hGroup.Read(pData, size);

	bool locked = false;
	try
	{
		StdJpeg jpeg(pData, size);
		const std::uint32_t width = jpeg.Width(), height = jpeg.Height();

		// create surface(s) - do not create an 8bit-buffer!
		if (!Create(width, height)) return false;

		// lock for writing data
		if (!Lock()) return false;
		locked = true;

		// put the data in the image
		for (std::uint32_t y = 0; y < height; ++y)
		{
			const auto row = jpeg.DecodeRow();
			for (std::uint32_t x = 0; x < width; ++x)
			{
				const auto pixel = static_cast<const uint8_t *>(row) + x * 3;
				SetPixDw(x, y, C4RGB(pixel[0], pixel[1], pixel[2]));
			}
		}
		jpeg.Finish();
	}
	catch (const std::runtime_error &e)
	{
		LogNTr(spdlog::level::err, "Could not create surface from JPEG file: {}", e.what());
	}

	// unlock
	if (locked) Unlock();
	// free data
	delete[] pData;
	// return if successful
	return true;
}

C4TexRef::C4TexRef(int iSize, bool fSingle) : LockCount{0}
{
	// zero fields
#ifndef USE_CONSOLE
	texName = 0;
#endif
	texLock.pBits = nullptr; fIntLock = false;
	// store size
	this->iSize = iSize;
	// add to texture manager
	if (!pTexMgr) pTexMgr = new C4TexMgr();
	pTexMgr->RegTex(this);
	// create texture: check ddraw
	if (!lpDDraw) return;
	if (!lpDDraw->DeviceReady()) return;

#ifndef USE_CONSOLE
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

	glGenTextures(1, &texName);

	if (!texName)
	{
		throw std::runtime_error{"Could not create texture"};
	}

	glBindTexture(GL_TEXTURE_2D, texName);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	// Default, changed in PerformBlt if necessary
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexImage2D(GL_TEXTURE_2D, 0, 4, iSize, iSize, 0, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, nullptr);
#endif

	// create mem array for texture creation
	texLock.pBits = new unsigned char[iSize * iSize * 4];
	texLock.Pitch = iSize * 4;
	memset(texLock.pBits, 0xff, texLock.Pitch * iSize);
	// Always locked
	LockSize = {0, 0, iSize, iSize};
}

C4TexRef::~C4TexRef()
{
	fIntLock = false;
	// free texture
#ifndef USE_CONSOLE
	if (pGL && pGL->pCurrCtx)
	{
		glDeleteTextures(1, &texName);
	}
#endif
	if (lpDDraw) delete[] texLock.pBits;
	texLock.pBits = nullptr;
	// remove from texture manager
	pTexMgr->UnregTex(this);
}

bool C4TexRef::LockForUpdate(const C4Rect rect)
{
	// already locked?
	if (texLock.pBits)
	{
		// sufficiently locked?
		if (
			LockSize.x <= rect.x && LockSize.x + LockSize.Wdt >= rect.x + rect.Wdt &&
			LockSize.y <= rect.y && LockSize.y + LockSize.Hgt >= rect.y + rect.Hgt
		)
		{
			return true;
		}
		else
		{
			// Commit previous changes to the texture
			Unlock();
		}
	}
	// lock
#ifndef USE_CONSOLE
	if (pGL)
	{
		// prepare texture data
		texLock.pBits = new unsigned char[rect.Wdt * rect.Hgt * 4];
		texLock.Pitch = rect.Wdt * 4;
		LockSize = rect;
		return true;
	}
	else
#endif
	{
		// nothing to do
	}
	// failure
	return false;
}

bool C4TexRef::Lock()
{
	// already locked?
	if (texLock.pBits) return true;
	LockSize = {0, 0, iSize, iSize};
	// lock
#ifndef USE_CONSOLE
	if (pGL)
	{
		// select context, if not already done
		if (!pGL->pCurrCtx) if (!pGL->MainCtx.Select()) return false;
		// get texture
		texLock.pBits = new unsigned char[iSize * iSize * 4];
		texLock.Pitch = iSize * 4;
		glBindTexture(GL_TEXTURE_2D, texName);
		glGetTexImage(GL_TEXTURE_2D, 0, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, texLock.pBits);
		++LockCount;
		return true;
	}
	else
#endif
	{
		// nothing to do
	}
	// failure
	return false;
}

void C4TexRef::Unlock([[maybe_unused]] bool noUpload)
{
	// locked?
	if (!texLock.pBits || fIntLock) return;
#ifndef USE_CONSOLE
	if (pGL)
	{
		if (!noUpload)
		{
			// select context, if not already done
			if (!pGL->pCurrCtx) if (!pGL->MainCtx.Select()) return;
			glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
			glBindTexture(GL_TEXTURE_2D, texName);
			glTexSubImage2D(GL_TEXTURE_2D, 0,
				LockSize.x, LockSize.y, LockSize.Wdt, LockSize.Hgt,
				GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, texLock.pBits);
		}
		if (!noUpload || Config.Graphics.CacheTexturesInRAM == -1 || LockCount < Config.Graphics.CacheTexturesInRAM)
		{
			delete[] texLock.pBits; texLock.pBits = nullptr;
		}
		// switch back to original context
	}
	else
#endif
	{
		// nothing to do
	}
}

bool C4TexRef::ClearRect(const C4Rect rect)
{
	// ensure locked
	if (!LockForUpdate(rect)) return false;
	// clear pixels
	for (int y = rect.y; y < rect.y + rect.Hgt; ++y)
	{
		for (int x = rect.x; x < rect.x + rect.Wdt; ++x)
			SetPix(x, y, 0xff000000);
	}
	// success
	return true;
}

bool C4TexRef::FillBlack()
{
	// ensure locked
	if (!Lock()) return false;
	// clear pixels
	std::fill_n(reinterpret_cast<std::uint32_t *>(texLock.pBits), iSize * iSize, 0);
	// success
	return true;
}

// texture manager

C4TexMgr::C4TexMgr()
{
	// clear textures
	Textures.clear();
}

C4TexMgr::~C4TexMgr()
{
	// unlock all textures
	IntUnlock();
}

void C4TexMgr::RegTex(C4TexRef *pTex)
{
	// add texture to list
	Textures.push_front(pTex);
}

void C4TexMgr::UnregTex(C4TexRef *pTex)
{
	// remove texture from list
	Textures.remove(pTex);
	// if list is empty, remove self
	if (Textures.empty()) { delete this; pTexMgr = nullptr; }
}

void C4TexMgr::IntLock()
{
	// lock all textures
	int j = Textures.size();
	for (std::list<C4TexRef *>::iterator i = Textures.begin(); j--; ++i)
	{
		C4TexRef *pRef = *i;
		if (pRef->Lock() && !pRef->texLock.pBits) pRef->fIntLock = true;
	}
}

void C4TexMgr::IntUnlock()
{
	// unlock all internally locked textures
	int j = Textures.size();
	for (std::list<C4TexRef *>::iterator i = Textures.begin(); j--; ++i)
	{
		C4TexRef *pRef = *i;
		if (pRef->fIntLock) { pRef->fIntLock = false; pRef->Unlock(); }
	}
}

C4TexMgr *pTexMgr;
const uint8_t FColors[] = { 31, 16, 39, 47, 55, 63, 71, 79, 87, 95, 23, 30, 99, 103 };
