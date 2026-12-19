/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* One request per process. Only the book on stdin and a bounded RGB reply on stdout. */
#include <mupdf/fitz.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static void render(fz_context *ctx, fz_document *doc, int number, int w, int h) {
    fz_page *page = fz_load_page(ctx, doc, number);
    fz_rect r = fz_bound_page(ctx, page);
    float x = r.x1 - r.x0, y = r.y1 - r.y0;
    if (!(x > 0 && y > 0 && isfinite(x) && isfinite(y))) exit(1);
    float scale = fminf((w - 2) / x, (h - 2) / y);
    fz_matrix m = fz_concat(fz_translate(-r.x0, -r.y0), fz_scale(scale, scale));
    fz_irect box = fz_round_rect(fz_transform_rect(r, m));
    if (!isfinite(scale) || box.x0 < -1 || box.y0 < -1 || box.x1 > w-1 || box.y1 > h-1) exit(1);
    fz_pixmap *pix = fz_new_pixmap_from_page(ctx, page, m, fz_device_rgb(ctx), 0);
    printf("%d %d\n", pix->w, pix->h);
    for (int i = 0; i < pix->h; i++)
        if (fwrite(pix->samples + i * pix->stride, 3, pix->w, stdout) != (size_t)pix->w) exit(1);
    fz_drop_pixmap(ctx, pix);
    fz_drop_page(ctx, page);
}

int main(int argc, char **argv) {
    if (argc != 5 || (strcmp(argv[1], "pdf") && strcmp(argv[1], "cbz"))) return 1;
    int page = atoi(argv[2]), w = atoi(argv[3]), h = atoi(argv[4]);
    if (w < 4 || h < 4 || w > 4096 || h > 4096) return 1;
    fz_context *ctx = fz_new_context(NULL, NULL, 24 << 20);
    if (!ctx) return 1;
    fz_try(ctx) {
        fz_register_document_handlers(ctx);
        fz_stream *in = fz_open_file_ptr_no_close(ctx, stdin);
        fz_document *doc = fz_open_document_with_stream(ctx, argv[1], in);
        if (fz_needs_password(ctx, doc)) exit(1);
        int n = fz_count_pages(ctx, doc);
        if (n <= 0 || n > 30000 || page >= n) exit(1);
        if (page < 0) printf("%d\n", n);
        else render(ctx, doc, page, w, h);
        fz_drop_document(ctx, doc);
        fz_drop_stream(ctx, in);
    }
    fz_catch(ctx) { return 1; }
    fz_drop_context(ctx);
    return fflush(stdout) != 0;
}
