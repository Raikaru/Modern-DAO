#include "objects.h"

namespace dao::gfx::game {

HRESULT describe(View view, D3DSURFACE_DESC *out)
{
    if (!view || !out) return D3DERR_INVALIDCALL;
    auto &t = *view.texture;
    auto &p = view.pixels();
    *out = {t.format, D3DRTYPE_SURFACE, t.usage, t.pool, D3DMULTISAMPLE_NONE, 0, p.width, p.height};
    return D3D_OK;
}

HRESULT describe(View view, D3DVOLUME_DESC *out)
{
    if (!view || !out) return D3DERR_INVALIDCALL;
    auto &t = *view.texture;
    auto &p = view.pixels();
    *out = {t.format, D3DRTYPE_VOLUME, t.usage, t.pool, p.width, p.height, p.depth};
    return D3D_OK;
}

HRESULT lockBox(Context &c, View view, D3DLOCKED_BOX *out, const D3DBOX *box, DWORD flags)
{
    if (!view || !out || view.texture->pixel.depth()) return D3DERR_INVALIDCALL;
    auto &p = view.pixels();
    auto &fmt = view.texture->pixel;
    const auto region = box ? *box : D3DBOX{0, 0, p.width, p.height, 0, p.depth};
    const auto block = fmt.blocked ? 4u : 1u;
    if (p.locked || region.Left >= region.Right || region.Top >= region.Bottom || region.Front >= region.Back ||
        region.Right > p.width || region.Bottom > p.height || region.Back > p.depth ||
        region.Left % block || region.Top % block) return D3DERR_INVALIDCALL;

    return attempt("lock", [&] {
        if (p.written && !(flags & D3DLOCK_DISCARD)) {
            std::lock_guard guard(c.lock);
            c.gpu.read(view);
        }
        p.prepare();
        p.locked = true;
        if (!(flags & D3DLOCK_READONLY)) {
            p.written = false;
            p.dirty = true;
        }
        auto at = region.Front * p.sliceBytes + region.Top / block * p.rowBytes + region.Left / block * fmt.bytes;
        *out = {int(p.rowBytes), int(p.sliceBytes), p.bytes.data() + at};
    });
}

HRESULT lockRect(Context &c, View view, D3DLOCKED_RECT *out, const RECT *rect, DWORD flags)
{
    if (!out) return D3DERR_INVALIDCALL;
    D3DBOX box{};
    if (rect) box = {unsigned(rect->left), unsigned(rect->top), unsigned(rect->right), unsigned(rect->bottom), 0, 1};
    D3DLOCKED_BOX data{};
    HRESULT result = lockBox(c, view, &data, rect ? &box : nullptr, flags);
    if (SUCCEEDED(result)) *out = {data.RowPitch, data.pBits};
    return result;
}

HRESULT unlock(View view)
{
    if (!view || !std::exchange(view.pixels().locked, false)) return D3DERR_INVALIDCALL;
    return D3D_OK;
}

} // namespace dao::gfx::game
