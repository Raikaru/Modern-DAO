# Camera matrices during material preparation

The Linux renderer computes the projection–view product and the rigid
inverse of the view when it installs a camera. All draws using that
camera share the two matrices. The part transform still changes for
every mesh. A combined transform still multiplies projection by view
first and then multiplies the result by the current part matrix.

`Renderer::ApplyCamera` sets the projection before calling
`RenderContext::SetViewMatrix`. Any new code that changes the projection
must follow the same sequence. The default context initializes both
products for the identity matrices. Separate contexts own their products.

## Live verification

A diagnostic Linux build recomputed each requested result from the
active camera and part matrices using the previous implementation.
It compared all 16 components bit for bit, before the usual optional
transpose. All comparisons passed. The counts use complete groups of
4,096 checks between consecutive reports within each active window.

| Campaign scene | Camera product only | Inverse view | Camera × part | Total |
| --- | ---: | ---: | ---: | ---: |
| Denerim Market, 34 s | 56,716 | 69,571 | 2,859,697 | 2,985,984 |
| City Gates, 5 s | 29,103 | 2,982 | 205,483 | 237,568 |
| Palace, 5 s | 27,291 | 2,590 | 285,511 | 315,392 |

The Market route covered 164.5 game units with 92 actors alive. Both
fights recorded health changes without player protection. The diagnostic
layer suppressed GPU draws during measurement and restored rendering for
the HUD checks. The counts show repeated use of the same camera terms.
They do not measure FPS or GPU time.

The `campaign_material_ranges` test exercises the real parameter provider
without a display. It checks 257 camera setups including the default
camera, independent changes of projection and view, and seven new part
transforms per setup. Both direct and transposed outputs are compared
with products built from scratch.
