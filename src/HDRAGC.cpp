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

#include "HDRAGC.h"
#include <math.h>
#include <stdio.h>

int spec_round(float val){
    int round = (int) val;
    if ((int)(val - 0.5f) == round)
        round++;
    return round;
}

#ifdef AVS_WINDOWS
void ApplyMessage( PVideoFrame* frame, const VideoInfo& vi, const char* message, int size, 
                   int textcolor, int halocolor, int bgcolor, IScriptEnvironment* env ) 
{
  Antialiaser antialiaser(vi.width, vi.height, "Arial", size);
  HDC hdcAntialias = antialiaser.GetDC();
  RECT r = { 4*8, 4*8, (vi.width-4)*8, (vi.height-4)*8 };
  DrawText(hdcAntialias, message, lstrlen(message), &r, DT_NOPREFIX|DT_CENTER);
  GdiFlush();
  if (vi.IsYUV()) {
    textcolor = RGB2YUV(textcolor);
    halocolor = RGB2YUV(halocolor);
  }
  antialiaser.Apply(vi, frame, (*frame)->GetPitch(), textcolor, halocolor);
}

/**** Inline helper functions ****/

inline static HFONT LoadFont(const char name[], int size, bool bold, bool italic) 
{
  return CreateFont( size, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL,
                     italic, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                     CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, FF_DONTCARE | DEFAULT_PITCH, name );
}
#endif // AVS_WINDOWS

AVSValue GetGain(PClip _child, PClip _dark_clip, void* user_data,IScriptEnvironment* env )
{
    PClip child = _child;
    PClip dark_clip = _dark_clip;
    AVSValue cn = env->GetVar("current_frame");
    if (!cn.IsInt())
        env->ThrowError("Average Plane: This filter can only be used within ConditionalFilter");
    int n = cn.AsInt();
    PVideoFrame src = child->GetFrame(n,env);
    VideoInfo vi = child->GetVideoInfo();

    PVideoFrame src2 = dark_clip->GetFrame(n,env);
    VideoInfo vi2 = dark_clip->GetVideoInfo();

    float gain = 1.0f;
    if (vi.IsRGB32()) {
        const unsigned char* srcp = src->GetReadPtr();
        int src_width = src->GetRowSize();
        int src_height = src->GetHeight();
        int src_pitch = src->GetPitch();

        int cluma = 0;
        for (int h=0; h < src_height;h++) {       // Loop from bottom line to top line.
            for (int w = 0; w < src_width/4; w++) {    // and from leftmost pixel to rightmost one. 
                unsigned int pixel = *((unsigned int *)srcp + w);
                int R = ((pixel & 0x00FF0000) >> 16);
                int G = ((pixel & 0x0000FF00) >> 8);
                int B = (pixel & 0x000000FF);
                cluma += (R + G + B) / 3;
            }                        // by temporarily treating the src and dst pointers as
                                     // pixel pointers intead of byte pointers
            srcp = srcp + src_pitch; // Add the pitch (note use of pitch and not width) of one line (in bytes) to the source pointer
        }

        const unsigned char* srcp2 = src2->GetReadPtr();
        int src_width2 = src2->GetRowSize();
        int src_height2 = src2->GetHeight();
        int src_pitch2 = src2->GetPitch();

        int cluma2 = 0;
        for (int h=0; h < src_height2;h++) {       // Loop from bottom line to top line.
            for (int w = 0; w < src_width2/4; w++) {    // and from leftmost pixel to rightmost one. 
                unsigned int pixel = *((unsigned int *)srcp2 + w);
                int R = ((pixel & 0x00FF0000) >> 16);
                int G = ((pixel & 0x0000FF00) >> 8);
                int B = (pixel & 0x000000FF);
                cluma2 += (R + G + B) / 3;
            }                           // by temporarily treating the src and dst pointers as
            srcp2 = srcp2 + src_pitch2; // Add the pitch (note use of pitch and not width) of one line (in bytes) to the source pointer
        }

        gain = (((float) cluma) / cluma2);
    }
    return AVSValue(gain);
}


HDRAGC::HDRAGC(PClip _child, int avg_lum, float max_gain, float min_gain, float coef_gain, float max_sat, float min_sat, float coef_sat, int circle,
                int avg_window, int response, float sigma, int verbose, int mode, IScriptEnvironment* env) :
GenericVideoFilter(_child)
{
    this->avg_lum = avg_lum;
    this->max_gain = max_gain;
    this->min_gain = min_gain;
    this->coef_gain = coef_gain;
    this->max_sat = max_sat;
    this->min_sat = min_sat;
    if (coef_sat == 0.0f)
        coef_sat = (max_sat - min_sat) / (max_gain - 1.0f);
    this->coef_sat = coef_sat;
    this->avg_window = (avg_window == -1 ? (int) ceil((float)vi.fps_numerator / vi.fps_denominator) / 2 : avg_window);
    this->response = response;
    this->circle = circle;
    if (this->avg_window < 0)
        this->avg_window = 1;
    if (this->response < 0)
        this->response = 1;
    this->sigma = sigma;
    if (sigma < 0.0f)
        sigma = 1.5f;
    this->verbose = verbose;
    this->mode = mode;

    last_gain = 0.0f;
    prev_gain = new float[this->avg_window];
    for (int i = 0; i < this->avg_window; i++)
        prev_gain[i] = 0.0f;

    for (int i = 0; i < 256; i++)
        for (int j = 0; j < 256; j++)
            weights[i][j] = expf(-powf(abs(logf(i + 0.1f) - logf(j + 0.1f))/logf(5.0f), 25.0f));

    PVideoFrame    src = child->GetFrame(0, env);
    src_width = src->GetRowSize();
    src_height = src->GetHeight();
    pixels = src_height * src_width / 4;

    y_lum = new int*[src_height];
    y_local = new float*[src_height];
    R = new int*[src_height];
    G = new int*[src_height];
    B = new int*[src_height];
    circleMat = new int*[2 * circle + 1];
    for (int i = 0; i < src_height; i++){
        y_lum[i] = new int[src_width/4];
        y_local[i] = new float[src_width/4];
        R[i] = new int[src_width/4];
        G[i] = new int[src_width/4];
        B[i] = new int[src_width/4];
    }
    for (int i = 0; i < 2 * circle + 1; i++)
        circleMat[i] = new int[2 * circle + 1];

    //float sigma = 1.5f;
    float length = 4.0f;
    float pi = 3.141593f;
    float alpha = 1.0f / (sigma * sqrt(2.0f * pi));
    float suma = 0.0f;

    
    for (int i = 0; i < 256; i++) {
        float x = (length - 2.0f * length * i / 255.0f);
        float prob = alpha * expf(-((x - (- avg_lum + 128.0f) * (2 * length) / 256.0f) * (x - (- avg_lum + 128.0f) * (2 * length) / 256.0f)) / (2.0f * sigma * sigma));
        suma += prob;
        gauss[i] = suma * pixels;
    }

    for (int i = 0; i < 256; i++) {
        gauss[i] = gauss[i] / suma;
    }

    for (int x = -circle; x < circle; x++)
        for (int y = -circle; y < circle; y++){
            if (x*x + y*y <= circle * circle)
                circleMat[x + circle][y + circle] = 1;
            else
                circleMat[x + circle][y + circle] = 0;
        }

    #define RLUM float (0.3086)
    #define GLUM float (0.6094)
    #define BLUM float (0.0820)

    int sat_size = (int) ((max_sat - 1.0f) * 100.0f) + 1;
    a = new float[sat_size];
    b = new float[sat_size];
    c = new float[sat_size];
    d = new float[sat_size];
    e = new float[sat_size];
    f = new float[sat_size];

    for (int i = 0; i < sat_size; i++) {
        a[i] = (1.0f - (1.0f + i / 100.f)) * RLUM;
        b[i] = a[i] + (1.0f + i / 100.f);
        c[i] = (1.0f - (1.0f + i / 100.f)) * GLUM;
        d[i] = c[i] + (1.0f + i / 100.f);
        e[i] = (1.0f - (1.0f + i / 100.f)) * BLUM;
        f[i] = e[i] + (1.0f + i / 100.f);
    }
}

HDRAGC::~HDRAGC()
{
    if (prev_gain)
        delete prev_gain;
    prev_gain = 0;
    // end copy src to dst
    for (int i = 0; i < src_height; i++){
        delete[] y_lum[i];
        delete[] y_local[i];
        delete[] R[i];
        delete[] G[i];
        delete[] B[i];
    }
    delete[] y_lum;
    delete[] y_local;
    delete[] R;
    delete[] G;
    delete[] B;

    delete[] a;
    delete[] b;
    delete[] c;
    delete[] d;
    delete[] e;
    delete[] f;
}

PVideoFrame __stdcall HDRAGC::GetFrame(int n, IScriptEnvironment* env)
{
    PVideoFrame    src = child->GetFrame(n, env);
    PVideoFrame dst = env->NewVideoFrame(vi);

    const unsigned char* srcp = src->GetReadPtr();
    unsigned char* dstp = dst->GetWritePtr();
    const int dst_pitch = dst->GetPitch();
    const int dst_width = dst->GetRowSize();
    const int dst_height = dst->GetHeight();
    const int src_pitch = src->GetPitch();

    int w, h;

    if (vi.IsRGB32()) {
        memset(hist, 0, 256 * sizeof(unsigned int));
        unsigned int sum = 0;
        unsigned int max = 0; 
        for (h=0; h < src_height;h++) {       // Loop from bottom line to top line.
            for (w = 0; w < src_width/4; w++) {    // and from leftmost pixel to rightmost one. 
                unsigned int pixel = *((unsigned int *)srcp + w);
                R[h][w] = ((pixel & 0x00FF0000) >> 16);
                G[h][w] = ((pixel & 0x0000FF00) >> 8);
                B[h][w] = (pixel & 0x000000FF);
                //y_lum[h][w] = RLUM * R[h][w] + GLUM* G[h][w] + BLUM * B[h][w];
                // No true lumination (because of better results)
                y_lum[h][w] = (R[h][w] + G[h][w] + B[h][w]) / 3;
                unsigned int lum = y_lum[h][w];
                hist[lum]++;
                sum += lum;
                if (lum > max)
                    max = lum;
            }                        // by temporarily treating the src and dst pointers as
                                     // pixel pointers intead of byte pointers
            srcp = srcp + src_pitch; // Add the pitch (note use of pitch and not width) of one line (in bytes) to the source pointer
        }

        if (mode == 0){
            for (h=0; h < src_height;h++) {       // Loop from bottom line to top line.
                int miny = h - circle;
                if (miny < 0)
                    miny = 0;
                int maxy = h + circle;
                if (maxy > src_height - 1)
                    maxy = src_height - 1;
                for (w = 0; w < src_width/4; w++) {    // and from leftmost pixel to rightmost one. 
                    int minx = w - circle;
                    if (minx < 0)
                        minx = 0;
                    int maxx = w + circle;
                    if (maxx > src_width / 4 - 1)
                        maxx = src_width / 4 - 1;
                    float y_local_h_w=0.0f;
                    float w_sum = 0.0f;
                    int y_lum_hw=y_lum[h][w];
                    for (int y = miny; y <= maxy; y++)
                        for (int x = minx; x <= maxx; x++){
                            if (circleMat[w - x + circle][h - y + circle]){
                                int y_lum_xy=y_lum[y][x];
                                float weight = weights[y_lum_xy][y_lum_hw];

                                w_sum += weight;
                                y_local_h_w += weight * y_lum_xy;
                            }
                        }
                        y_local[h][w] = y_local_h_w/w_sum;
                }
            }
        }
        else
        {
            for (h = 0; h < src_height;h++) {       // Loop from bottom line to top line.
                int miny = h - circle;
                if (miny < 0)
                    miny = 0;
                int maxy = h + circle;
                if (maxy > src_height - 1)
                    maxy = src_height - 1;
                for (w = 0; w < src_width/4; w++) {    // and from leftmost pixel to rightmost one. 
                    int minx = w - circle;
                    if (minx < 0)
                        minx = 0;
                    int maxx = w + circle;
                    if (maxx > src_width / 4 - 1)
                        maxx = src_width / 4 - 1;
                    float y_local_h_w = 0.0f;
                    float w_sum = 0.0f;
                    int y_lum_hw = y_lum[h][w];
                    for (int x = minx; x <= maxx; x++){
                        int y_lum_xy = y_lum[h][x];
                        float weight = weights[y_lum_xy][y_lum_hw];

                        w_sum += weight;
                        y_local_h_w += weight * y_lum_xy;
                    }
                    y_local[h][w] = y_local_h_w / w_sum;

                    y_local_h_w = 0.0f;
                    w_sum = 0.0f;
                    y_lum_hw = y_lum[h][w];
                    for (int y = miny; y <= maxy; y++){
                        int y_lum_xy = y_lum[y][w];
                        float weight = weights[y_lum_xy][y_lum_hw];

                        w_sum += weight;
                        y_local_h_w += weight * y_lum_xy;
                    }
                    y_local[h][w] = (y_local[h][w] + y_local_h_w / w_sum) / 2;

                }
            }
        }

        sum = 0;
        int val = 0;

        int before = 0;
        for (int i = 0; i < 256; i++){
            before += i * hist[i];
        }


        for (int i = 9; i < 193; i++){
            sum += hist[i];
            val += i * hist[i];
        }

        float choosen;
        float curr_max_gain = choosen = /*avg_lum*/ 128.0f * coef_gain / ((float)val / sum);
        if (curr_max_gain < min_gain)
            curr_max_gain = min_gain;
        if (curr_max_gain > max_gain)
            curr_max_gain = max_gain;

        if (last_gain == 0.0f){
            index = 0;
            last_gain = curr_max_gain;
        }
        prev_gain[index++] = curr_max_gain;
        index %= avg_window;
        float curr_gain = AvgGain();
        if (abs(curr_gain - last_gain)/last_gain * 100 > response){
            if (curr_gain < last_gain)
                last_gain = last_gain * (100 - response) / 100;
            else
                last_gain = last_gain * (100 + response) / 100;
        }
        else
            last_gain = curr_gain;
        curr_max_gain = last_gain;


        sum = 0;
        float last_y = 0.0f;
        int last_hist = 0;
        float YLUT[256];
        int gauss_i = 0;
        float limit = 204.0f / curr_max_gain;
        for (int i = 0; i < 256; i++){
            sum += hist[i];
            while (sum > gauss[gauss_i])
                gauss_i++;
            float new_lum = (float) gauss_i;
            float max_lum = last_y;
            if (last_y >= 235.0f)
                max_lum += 1.0f;
            else if (i < limit)
                max_lum += curr_max_gain;
            else
                max_lum += (curr_max_gain - sqrt((i - limit) / (235.0f - limit) * (last_y - limit) / (235.0f - limit)) * (curr_max_gain - 1.0f));
            if (new_lum > max_lum)
                new_lum = max_lum;
            if (new_lum < i)
                new_lum = (float) i;
            last_hist = gauss_i;
            YLUT[i] = last_y = new_lum;
        }

        
        int after = 0;
        for (h = 0; h < src_height;h++) {       // Loop from bottom line to top line.
            for (w = 0; w < src_width/4; w++) {    // and from leftmost pixel to rightmost one. 
                float gain = YLUT[spec_round(y_local[h][w])] / y_local[h][w];
                if (gain < 1.0f)
                    gain = 1.0f;
                else if (gain > curr_max_gain)
                    gain = curr_max_gain;

                int red = R[h][w];
                int green = G[h][w];
                int blue = B[h][w];

                float fSat = (gain - 1.0f) * coef_sat + min_sat - 1.0f;
                if (fSat > max_sat - 1.0f)
                    fSat = max_sat - 1.0f;
                else if (fSat < min_sat - 1.0f)
                    fSat = min_sat - 1.0f;
                int sat = (int) (fSat * 100.0f);

                int redN = (int) ((b[sat] * red + c[sat] * green + e[sat] * blue) * gain);
                int greenN = (int) ((a[sat] * red + d[sat] * green + e[sat] * blue) * gain);
                int blueN = (int) ((a[sat] * red + c[sat] * green + f[sat] * blue) * gain);
                redN = redN > 255 ? 255 : (redN < 0 ? 0 : redN);
                greenN = greenN > 255 ? 255 : (greenN < 0 ? 0 : greenN);
                blueN = blueN > 255 ? 255 : (blueN < 0 ? 0 : blueN);

                after += (redN + greenN + blueN) / 3;
                unsigned int new_pixel = (redN << 16) | (greenN << 8) | blueN;
                *((unsigned int *)dstp + w) = new_pixel;    // Copy each whole pixel from source to destination.
            }                        // by temporarily treating the src and dst pointers as
            dstp = dstp + dst_pitch; // Add the pitch to the destination pointer.
        }

#ifdef AVS_WINDOWS
        if (verbose != 0){
            char text[256];
            sprintf(text,"%f", curr_max_gain);
            ApplyMessage(&dst, vi, text, vi.width/4, 0xa0a0a0,0,0 , env );
        }
#endif
    }

    return dst;
}

float HDRAGC::AvgGain(){
    float sum = 0.0f;
    int avail = 0;
    for (int i = 0; i < avg_window; i++)
        if (prev_gain[i] != 0.0f){
            avail++;
            sum += prev_gain[i];
        }
    return sum / avail;
}

// This is the function that created the filter, when the filter has been called.
// This can be used for simple parameter checking, so it is possible to create different filters,
// based on the arguments recieved.
AVSValue __cdecl Create_GetGain(AVSValue args, void* user_data, IScriptEnvironment* env) {
    return GetGain(args[0].AsClip(),args[1].AsClip(),0,env);
    // Calls the constructor with the arguments provied.
}

AVSValue __cdecl Create_HDRAGC(AVSValue args, void* user_data, IScriptEnvironment* env) {
    return new HDRAGC(args[0].AsClip(),
                        args[1].AsInt(128), 
                        (float) args[2].AsFloat(3.0),
                        (float) args[3].AsFloat(1.0),
                        (float) args[4].AsFloat(1.0),
                        (float) args[5].AsFloat(2.0),
                        (float) args[6].AsFloat(1.0),
                        (float) args[7].AsFloat(1.0),
                        args[8].AsInt(7),
                        args[9].AsInt(1),
                        args[10].AsInt(100),
                        (float) args[11].AsFloat(1.5),
                        args[12].AsInt(0),
                        args[13].AsInt(1),
                        env);
}

// The following function is the function that actually registers the filter in AviSynth
// It is called automatically, when the plugin is loaded to see which functions this filter contains.

extern "C" __declspec(dllexport) const char* __stdcall AvisynthPluginInit2(IScriptEnvironment* env) {
    env->AddFunction("HDRAGC","c[avg_lum]i[max_gain]f[min_gain]f[coef_gain]f[max_sat]f[min_sat]f[coef_sat]f[circle]i[avg_window]i[response]i[sigma]f[debug]i[mode]i",Create_HDRAGC,0);
    env->AddFunction("GetGain","c[dark_clip]c",Create_GetGain,0);
    // The AddFunction has the following paramters:
    // AddFunction(Filtername , Arguments, Function to call,0);
    
    // Arguments is a string that defines the types and optional names of the arguments for you filter.
    // c - Video Clip
    // i - Integer number
    // f - Float number
    // s - String
    // b - boolean

    return "HDR AGC 0.1.5 plugin";
    // A freeform name of the plugin.
}

/******************************
 *******   Anti-alias    ******
 *****************************/

Antialiaser::Antialiaser(int width, int height, const char fontname[], int size)
 : w(width), h(height)
{
#ifdef AVS_WINDOWS
  struct {
    BITMAPINFOHEADER bih;
    RGBQUAD clr[2];
  } b;

  b.bih.biSize                    = sizeof(BITMAPINFOHEADER);
  b.bih.biWidth                   = width * 8 + 32;
  b.bih.biHeight                  = height * 8 + 32;
  b.bih.biBitCount                = 1;
  b.bih.biPlanes                  = 1;
  b.bih.biCompression             = BI_RGB;
  b.bih.biXPelsPerMeter   = 0;
  b.bih.biYPelsPerMeter   = 0;
  b.bih.biClrUsed                 = 2;
  b.bih.biClrImportant    = 2;
  b.clr[0].rgbBlue = b.clr[0].rgbGreen = b.clr[0].rgbRed = 0;
  b.clr[1].rgbBlue = b.clr[1].rgbGreen = b.clr[1].rgbRed = 255;

  hdcAntialias = CreateCompatibleDC(NULL);
  hbmAntialias = CreateDIBSection
    ( hdcAntialias,
      (BITMAPINFO *)&b,
      DIB_RGB_COLORS,
      &lpAntialiasBits,
      NULL,
      0 );
  hbmDefault = (HBITMAP)SelectObject(hdcAntialias, hbmAntialias);

  HFONT newfont = LoadFont(fontname, size, true, false);
  hfontDefault = (HFONT)SelectObject(hdcAntialias, newfont);

  SetMapMode(hdcAntialias, MM_TEXT);
  SetTextColor(hdcAntialias, 0xffffff);
  SetBkColor(hdcAntialias, 0);

  alpha_bits = new char[width*height*2];

  dirty = true;
#endif
}

Antialiaser::~Antialiaser() {
#ifdef AVS_WINDOWS
  DeleteObject(SelectObject(hdcAntialias, hbmDefault));
  DeleteObject(SelectObject(hdcAntialias, hfontDefault));
  DeleteDC(hdcAntialias);
#endif
  delete[] alpha_bits;
}

#ifdef AVS_WINDOWS
HDC Antialiaser::GetDC() {
  dirty = true;
  return hdcAntialias;
}
#endif

void Antialiaser::Apply( const VideoInfo& vi, PVideoFrame* frame, int pitch, int textcolor, 
                         int halocolor ) 
{
  if (vi.IsRGB32())
    ApplyRGB32((*frame)->GetWritePtr(), pitch, textcolor, halocolor);
  else if (vi.IsRGB24())
    ApplyRGB24((*frame)->GetWritePtr(), pitch, textcolor, halocolor);
  else if (vi.IsYUY2())
    ApplyYUY2((*frame)->GetWritePtr(), pitch, textcolor, halocolor);
  else if (vi.IsYV12())
    ApplyYV12((*frame)->GetWritePtr(), pitch, textcolor, halocolor, (*frame)->GetPitch(PLANAR_U),(*frame)->GetWritePtr(PLANAR_U),(*frame)->GetWritePtr(PLANAR_V));
}

void Antialiaser::ApplyYV12(unsigned char* buf, int pitch, int textcolor, int halocolor, int pitchUV, unsigned char* bufU, unsigned char* bufV) {
  if (dirty) GetAlphaRect();
  int Ytext = ((textcolor>>16)&255), Utext = ((textcolor>>8)&255), Vtext = (textcolor&255);
  int Yhalo = ((halocolor>>16)&255), Uhalo = ((halocolor>>8)&255), Vhalo = (halocolor&255);
  int w2 = w*2;
  char* alpha = alpha_bits;
  int h_half = h/2;

  for (int y=0; y<h_half; y++) {
    for (int x=0; x<w; x+=2) {
      int x2 = x<<1;  // Supersampled (alpha) x position.
      if (*(int32_t*)&alpha[x2] || *(int32_t*)&alpha[x2+w2]) {
        buf[x+0] = (buf[x+0] * (64-alpha[x2+0]-alpha[x2+1]) + Ytext * alpha[x2+0] + Yhalo * alpha[x2+1]) >> 6;
        buf[x+1] = (buf[x+1] * (64-alpha[x2+2]-alpha[x2+3]) + Ytext * alpha[x2+2] + Yhalo * alpha[x2+3]) >> 6;

        buf[x+0+pitch] = (buf[x+0+pitch] * (64-alpha[x2+0+((w2))]-alpha[x2+1+(w2)]) + Ytext * alpha[x2+0+w2] + Yhalo * alpha[x2+1+w2]) >> 6;
        buf[x+1+pitch] = (buf[x+1+pitch] * (64-alpha[x2+2+(w2)]-alpha[x2+3+(w2)]) + Ytext * alpha[x2+2+w2] + Yhalo * alpha[x2+3+w2]) >> 6;

        int auv1 = (alpha[x2] + alpha[x2+2] + alpha[x2+w2] + alpha[x2+2+w2]) >> 1;
        int auv2 = (alpha[x2+1] + alpha[x2+3] + alpha[x2+1+w2] + alpha[x2+3+w2]) >> 1;

        bufU[x>>1] = (bufU[x>>1] * (128-auv1-auv2) + Utext * auv1 + Uhalo * auv2) >> 7;
        bufV[x>>1] = (bufV[x>>1] * (128-auv1-auv2) + Vtext * auv1 + Vhalo * auv2) >> 7;
      }
    }
    buf += pitch*2;
    bufU += pitchUV;
    bufV += pitchUV;
    alpha += w*4;
  }
}


void Antialiaser::ApplyYUY2(unsigned char* buf, int pitch, int textcolor, int halocolor) {
  if (dirty) GetAlphaRect();
  int Ytext = ((textcolor>>16)&255), Utext = ((textcolor>>8)&255), Vtext = (textcolor&255);
  int Yhalo = ((halocolor>>16)&255), Uhalo = ((halocolor>>8)&255), Vhalo = (halocolor&255);
  char* alpha = alpha_bits;
  for (int y=h; y>0; --y) {
    for (int x=0; x<w; x+=2) {
      if (*(int32_t*)&alpha[x*2]) {
        buf[x*2+0] = (buf[x*2+0] * (64-alpha[x*2+0]-alpha[x*2+1]) + Ytext * alpha[x*2+0] + Yhalo * alpha[x*2+1]) >> 6;
        buf[x*2+2] = (buf[x*2+2] * (64-alpha[x*2+2]-alpha[x*2+3]) + Ytext * alpha[x*2+2] + Yhalo * alpha[x*2+3]) >> 6;
        int auv1 = alpha[x*2]+alpha[x*2+2];
        int auv2 = alpha[x*2+1]+alpha[x*2+3];
        buf[x*2+1] = (buf[x*2+1] * (128-auv1-auv2) + Utext * auv1 + Uhalo * auv2) >> 7;
        buf[x*2+3] = (buf[x*2+3] * (128-auv1-auv2) + Vtext * auv1 + Vhalo * auv2) >> 7;
      }
    }
    buf += pitch;
    alpha += w*2;
  }
}


void Antialiaser::ApplyRGB24(unsigned char* buf, int pitch, int textcolor, int halocolor) {
  if (dirty) GetAlphaRect();
  int Rtext = ((textcolor>>16)&255), Gtext = ((textcolor>>8)&255), Btext = (textcolor&255);
  int Rhalo = ((halocolor>>16)&255), Ghalo = ((halocolor>>8)&255), Bhalo = (halocolor&255);
  char* alpha = alpha_bits + (h-1)*w*2;
  for (int y=h; y>0; --y) {
    for (int x=0; x<w; ++x) {
      int textalpha = alpha[x*2+0];
      int haloalpha = alpha[x*2+1];
      if (textalpha | haloalpha) {
        buf[x*3+0] = (buf[x*3+0] * (64-textalpha-haloalpha) + Btext * textalpha + Bhalo * haloalpha) >> 6;
        buf[x*3+1] = (buf[x*3+1] * (64-textalpha-haloalpha) + Gtext * textalpha + Ghalo * haloalpha) >> 6;
        buf[x*3+2] = (buf[x*3+2] * (64-textalpha-haloalpha) + Rtext * textalpha + Rhalo * haloalpha) >> 6;
      }
    }
    buf += pitch;
    alpha -= w*2;
  }
}


void Antialiaser::ApplyRGB32(unsigned char* buf, int pitch, int textcolor, int halocolor) {
  if (dirty) GetAlphaRect();
  int Rtext = ((textcolor>>16)&255), Gtext = ((textcolor>>8)&255), Btext = (textcolor&255);
  int Rhalo = ((halocolor>>16)&255), Ghalo = ((halocolor>>8)&255), Bhalo = (halocolor&255);
  char* alpha = alpha_bits + (h-1)*w*2;
  for (int y=h; y>0; --y) {
    for (int x=0; x<w; ++x) {
      int textalpha = alpha[x*2+0];
      int haloalpha = alpha[x*2+1];
      if (textalpha | haloalpha) {
        buf[x*4+0] = (buf[x*4+0] * (64-textalpha-haloalpha) + Btext * textalpha + Bhalo * haloalpha) >> 6;
        buf[x*4+1] = (buf[x*4+1] * (64-textalpha-haloalpha) + Gtext * textalpha + Ghalo * haloalpha) >> 6;
        buf[x*4+2] = (buf[x*4+2] * (64-textalpha-haloalpha) + Rtext * textalpha + Rhalo * haloalpha) >> 6;
      }
    }
    buf += pitch;
    alpha -= w*2;
  }
}


void Antialiaser::GetAlphaRect() {

  dirty = false;

  static unsigned char bitcnt[256],    // bit count
              bitexl[256],    // expand to left bit
              bitexr[256];    // expand to right bit
  static bool fInited = false;

  if (!fInited) {
    int i;

    for(i=0; i<256; i++) {
      unsigned char b=0, l=0, r=0;

      if (i&  1) { b=1; l|=0x01; r|=0xFF; }
      if (i&  2) { ++b; l|=0x03; r|=0xFE; }
      if (i&  4) { ++b; l|=0x07; r|=0xFC; }
      if (i&  8) { ++b; l|=0x0F; r|=0xF8; }
      if (i& 16) { ++b; l|=0x1F; r|=0xF0; }
      if (i& 32) { ++b; l|=0x3F; r|=0xE0; }
      if (i& 64) { ++b; l|=0x7F; r|=0xC0; }
      if (i&128) { ++b; l|=0xFF; r|=0x80; }

      bitcnt[i] = b;
      bitexl[i] = l;
      bitexr[i] = r;
    }

    fInited = true;
  }

  int srcpitch = (w+4+3) & -4;

  char* dst = alpha_bits;
  for (int y=0; y<h; ++y) {
    unsigned char* src = (unsigned char*)lpAntialiasBits + ((h-y-1)*8 + 20) * srcpitch + 2;
    int wt = w;
    do {
      int alpha1, alpha2;
      int i;
      unsigned char bmasks[8], tmasks[8];

      alpha1 = alpha2 = 0;

      unsigned char tmp = 0;
      for (i=0; i<8; i++) {
        tmp |= src[srcpitch*i];
        tmp |= src[srcpitch*i-1];
        tmp |= src[srcpitch*i+1];
        tmp |= src[srcpitch*(-8+i)];
        tmp |= src[srcpitch*(-8+i)-1];
        tmp |= src[srcpitch*(-8+i)+1];
        tmp |= src[srcpitch*(8+i)];
        tmp |= src[srcpitch*(8+i)-1];
        tmp |= src[srcpitch*(8+i)+1];
      }

#if 0
      unsigned int tmp;
      __asm {           // test if the whole area isn't just plain black
        mov edx, srcpitch
        mov esi, src
        mov ecx, edx
        dec esi
        shl ecx, 3
        sub esi, ecx  ; src - 8*pitch - 1

        mov eax, [esi]  ; repeat 24 times
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]
        add esi, edx
        or eax, [esi]

        and eax, 0x00ffffff
        mov tmp, eax
      }
#endif

      if (tmp != 0) {     // quick exit in a common case
        for (i=0; i<8; i++)
          alpha1 += bitcnt[src[srcpitch*i]];

        unsigned char cenmask = 0, mask1, mask2;

        for(i=0; i<=8; i++) {
          cenmask |= (unsigned char)(((long)-src[srcpitch*i  ])>>31);
          cenmask |= bitexl[src[srcpitch*i-1]];
          cenmask |= bitexr[src[srcpitch*i+1]];
        }

        mask1 = mask2 = cenmask;

        for(i=0; i<8; i++) {
          mask1 |= (unsigned char)(((long)-src[srcpitch*(-i)])>>31);
          mask1 |= bitexl[src[srcpitch*(-8+i)-1]];
          mask1 |= bitexr[src[srcpitch*(-8+1)+1]];
          mask2 |= (unsigned char)(((long)-src[srcpitch*(8+i)])>>31);
          mask2 |= bitexl[src[srcpitch*(8+i)-1]];
          mask2 |= bitexr[src[srcpitch*(8+i)+1]];

          tmasks[i] = mask1;
          bmasks[i] = mask2;
        }

        for(i=0; i<8; i++) {
          alpha2 += bitcnt[cenmask | tmasks[7-i] | bmasks[i]];
        }
      }

      dst[0] = alpha1;
      dst[1] = alpha2-alpha1;
      dst += 2;
      ++src;
    } while(--wt);
  }
}
