#ifdef _WIN32
#include_next <objbase.h>
#else
#pragma once
#include "windows.h"
#define DECLARE_INTERFACE(t) struct t
#define DECLARE_INTERFACE_(t,b) struct t : public b
#ifndef DECLARE_INTERFACE_IID_
#define DECLARE_INTERFACE_IID_(t,b,uuid) DECLARE_INTERFACE_(t,b)
#endif
#ifndef STDAPI
#define STDAPI extern "C" HRESULT
#define STDAPI_(t) extern "C" t
#endif
#define STDMETHOD(name) virtual HRESULT name
#define STDMETHOD_(type,name) virtual type name
#define STDMETHODIMP HRESULT
#define STDMETHODCALLTYPE
#define THIS
#define THIS_
#define PURE = 0
struct IUnknown {
    virtual HRESULT QueryInterface(REFIID id, void **value) = 0;
    virtual ULONG AddRef() = 0;
    virtual ULONG Release() = 0;
};
using LPUNKNOWN = IUnknown *;
DEFINE_GUID(IID_IUnknown, 0, 0, 0, 0xc0, 0, 0, 0, 0, 0, 0, 0x46)
#define interface struct
#endif
