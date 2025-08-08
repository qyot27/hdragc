/*
** ** (c) 2005 - Paviko
** 
** This program is free software; you can redistribute it and/or modify
** it under the terms of the GNU General Public License as published by
** the Free Software Foundation; either version 2 of the License, or
** (at your option) any later version.
** 
** This program is distributed in the hope that it will be useful,
** but WITHOUT ANY WARRANTY; without even the implied warranty of
** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
** GNU General Public License for more details.
** 
** You should have received a copy of the GNU General Public License
** along with this program; if not, write to the Free Software 
** Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA 02111-1307, USA.
*/

#ifndef __AGC_ANALYSE__
#define __AGC_ANALYSE__

#ifdef AVS_WINDOWS
#include <windows.h>
#else
#include <avs/posix.h>
#endif

#include <avisynth.h>

class HDRAGC : public GenericVideoFilter {
protected:
    int max_lum;
    int avg_lum;
    float max_gain;
    float min_gain;
    float coef_gain;
    float max_sat;
    float min_sat;
    float coef_sat;
    int avg_window;
    int response;
    float sigma;
    int verbose;
    int mode;

    float* prev_gain;

    float last_gain;
    int index;

    int gain;
    unsigned int hist[256];
    float gauss[256];
    float weights[256][256];
    int src_width;
    int src_height;
    int pixels;
    int** y_lum;
    float** y_local;
    int** R;
    int** G;
    int** B;
    int circle;
    int** circleMat;

    float* a;
    float* b;
    float* c;
    float* d;
    float* e;
    float* f;
public :

    HDRAGC(PClip _child, int avg_lum, float max_gain, float min_gain, float coef_gain, float max_sat, float min_sat, float coef_sat, int circle,
                int avg_window, int response, float sigma, int verbose, int mode, IScriptEnvironment* env);
    ~HDRAGC();

    PVideoFrame __stdcall GetFrame(int n, IScriptEnvironment* env);
    float AvgGain();
};

class Antialiaser 
/**
  * Helper class to anti-alias text
 **/
{  
public:
  Antialiaser(int width, int height, const char fontname[], int size);
  virtual ~Antialiaser();
#ifdef AVS_WINDOWS
  HDC GetDC();
#endif
  
  void Apply(const VideoInfo& vi, PVideoFrame* frame, int pitch, int textcolor, int halocolor);
  void ApplyYV12(BYTE* buf, int pitch, int textcolor, int halocolor, int UVpitch,BYTE* bufV,BYTE* bufU);
  void ApplyYUY2(BYTE* buf, int pitch, int textcolor, int halocolor);
  void ApplyRGB24(BYTE* buf, int pitch, int textcolor, int halocolor);
  void ApplyRGB32(BYTE* buf, int pitch, int textcolor, int halocolor);  

private:
  const int w, h;
#ifdef AVS_WINDOWS
  HDC hdcAntialias;
  HBITMAP hbmAntialias;
#endif
  void* lpAntialiasBits;
#ifdef AVS_WINDOWS
  HFONT hfontDefault;
  HBITMAP hbmDefault;
#endif
  char* alpha_bits;
  bool dirty;

  void GetAlphaRect();
};

#endif