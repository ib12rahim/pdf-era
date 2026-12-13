// PDF ERA - shared editing helpers for the PdfDocument implementation files (not a public header).
#pragma once
#include "PdfDocument.h"

namespace era {

// Draws PDF ERA's own appearance for standard review stamps (upright on rotated pages).
void writeStampAppearance(fz_context *ctx, pdf_annot *a);
// Measurement comments: write /Measure (scale = real units per point).
void writeMeasure(fz_context *ctx, pdf_obj *annot, double scale, const QString &unit);
// Image stamp: stores the image (/ERAImage) for PDF ERA's own appearance.
void setStampImage(fz_context *ctx, pdf_annot *a, const QString &file);
// PDF ERA's custom stamps (ERA_*): true when the appearance was written.
bool writeEraStampAppearance(fz_context *ctx, pdf_annot *a);
// Measurement comments: recompute the value and caption from the geometry (before pdf_update_annot) and
// add the label of perimeters and areas to the appearance (after).
void remeasure(fz_context *ctx, pdf_annot *a);
void labelMeasurement(fz_context *ctx, pdf_annot *a);
// pdf_update_annot that keeps a standard stamp's drawn box and writes its appearance.
void updateAnnot(fz_context *ctx, pdf_annot *a);

template <typename F>
bool PdfDocument::editPage(int page, const char *opName, F &&fn, QString *error)
{
    if (!m_isPdf || page < 0 || page >= pageCount())
        return false;
    fz_context *ctx = tctx();
    bool ok = true;
    {
        QMutexLocker lock(&m_docMutex);
        pdf_document *pdf = pdf_specifics(ctx, m_doc);
        pdf_page *pg = nullptr;
        fz_var(pg);
        fz_try(ctx)
        {
            if (!m_journal) {
                pdf_enable_journal(ctx, pdf);
                m_journal = true;
            }
            pg = pdf_load_page(ctx, pdf, page);
            pdf_begin_operation(ctx, pdf, opName);
            fz_try(ctx)
            {
                fn(ctx, pdf, pg);
                pdf_end_operation(ctx, pdf);
            }
            fz_catch(ctx)
            {
                pdf_abandon_operation(ctx, pdf);
                fz_rethrow(ctx);
            }
        }
        fz_always(ctx)
            fz_drop_page(ctx, reinterpret_cast<fz_page *>(pg));
        fz_catch(ctx)
        {
            ok = false;
            if (error)
                *error = lastError(ctx);
        }
    }
    if (ok)
        documentEdited(page);
    return ok;
}

} // namespace era
