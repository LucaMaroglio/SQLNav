// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Controllo di QTBUG-147602, usato da scripts/macos-package.sh. Qt 6.11.0 e
// 6.11.1 passano a CGImageCreate uno spazio colore già rilasciato: i macOS
// usciti dal 26 ottobre 2026 (27.2, 26.7.2, 15.8.2) fermano l'app, i precedenti
// no. Questa libreria, caricata con DYLD_INSERT_LIBRARIES, segue i riferimenti
// dell'ultimo spazio colore creato e rivela l'errore su qualsiasi versione.

#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>

static const void *lastSpace;
static int references, calls, released;

static CGColorSpaceRef createWithICCData(CFTypeRef data)
{
    CGColorSpaceRef space = CGColorSpaceCreateWithICCData(data);
    lastSpace = space;
    references = 1;
    return space;
}

static CGColorSpaceRef createWithName(CFStringRef name)
{
    CGColorSpaceRef space = CGColorSpaceCreateWithName(name);
    lastSpace = space;
    references = 1;
    return space;
}

static CFTypeRef retain(CFTypeRef object)
{
    if (object && object == lastSpace)
        ++references;
    return CFRetain(object);
}

static void release(CFTypeRef object)
{
    if (object && object == lastSpace)
        --references;
    CFRelease(object);
}

static CGImageRef createImage(size_t width, size_t height, size_t bitsPerComponent, size_t bitsPerPixel,
                              size_t bytesPerRow, CGColorSpaceRef space, CGBitmapInfo info,
                              CGDataProviderRef provider, const CGFloat *decode, bool interpolate,
                              CGColorRenderingIntent intent)
{
    ++calls;
    if (space && space == lastSpace && references <= 0)
        ++released;
    return CGImageCreate(width, height, bitsPerComponent, bitsPerPixel, bytesPerRow, space, info,
                         provider, decode, interpolate, intent);
}

__attribute__((used, section("__DATA,__interpose"))) static const struct {
    const void *replacement, *original;
} interposed[] = {
    {(const void *)createWithICCData, (const void *)CGColorSpaceCreateWithICCData},
    {(const void *)createWithName, (const void *)CGColorSpaceCreateWithName},
    {(const void *)retain, (const void *)CFRetain},
    {(const void *)release, (const void *)CFRelease},
    {(const void *)createImage, (const void *)CGImageCreate},
};

__attribute__((destructor)) static void report(void)
{
    fprintf(stderr, "colorspace-check: %d immagini, %d errori\n", calls, released);
}
