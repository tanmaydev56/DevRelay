// UI Automation: lets screen readers and test tools see and use the drawn controls.
#include "relay.h"
#include <ole2.h>
#include <uiautomation.h>

static BSTR text(const std::wstring& s) { return SysAllocStringLen(s.data(), (UINT)s.size()); }
class Node;
static Node* make(HWND, int id);

// id 0 is the window itself; the rest name an Element. Nodes look the element up on every
// call, so one that outlives its control answers "not available" instead of crashing.
class Node final : public IRawElementProviderSimple, public IRawElementProviderFragment, public IRawElementProviderFragmentRoot,
                   public IInvokeProvider, public IToggleProvider, public IValueProvider, public ISelectionItemProvider {
    LONG refs = 1;
    HWND window;
    int id;
    const Element* find() const { return id ? ui_find(id) : nullptr; }

public:
    Node(HWND w, int i) : window(w), id(i) {}
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override {
        LONG n = InterlockedDecrement(&refs);
        if (!n) delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        *out = nullptr;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IRawElementProviderSimple)) *out = static_cast<IRawElementProviderSimple*>(this);
        else if (iid == __uuidof(IRawElementProviderFragment)) *out = static_cast<IRawElementProviderFragment*>(this);
        else if (iid == __uuidof(IRawElementProviderFragmentRoot) && !id) *out = static_cast<IRawElementProviderFragmentRoot*>(this);
        else if (iid == __uuidof(IInvokeProvider)) *out = static_cast<IInvokeProvider*>(this);
        else if (iid == __uuidof(IToggleProvider)) *out = static_cast<IToggleProvider*>(this);
        else if (iid == __uuidof(IValueProvider)) *out = static_cast<IValueProvider*>(this);
        else if (iid == __uuidof(ISelectionItemProvider)) *out = static_cast<ISelectionItemProvider*>(this);
        if (!*out) return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }

    // IRawElementProviderSimple
    HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* out) override {
        *out = (ProviderOptions)(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID pattern, IUnknown** out) override {
        *out = nullptr;
        const Element* e = find();
        if (!e) return S_OK;
        if (pattern == UIA_InvokePatternId && (e->role == Role::Button || e->role == Role::Row)) *out = static_cast<IInvokeProvider*>(this);
        if (pattern == UIA_TogglePatternId && e->role == Role::Toggle) *out = static_cast<IToggleProvider*>(this);
        if (pattern == UIA_ValuePatternId && e->role == Role::Edit) *out = static_cast<IValueProvider*>(this);
        if (pattern == UIA_SelectionItemPatternId && e->role == Role::Row) *out = static_cast<ISelectionItemProvider*>(this);
        if (*out) AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID property, VARIANT* v) override {
        VariantInit(v);
        const Element* e = find();
        if (id && !e) return UIA_E_ELEMENTNOTAVAILABLE;
        auto flag = [&](bool b) { v->vt = VT_BOOL; v->boolVal = b ? VARIANT_TRUE : VARIANT_FALSE; };
        switch (property) {
        case UIA_NamePropertyId: v->vt = VT_BSTR; v->bstrVal = text(e ? e->name : L"DevRelay"); break;
        case UIA_AutomationIdPropertyId: v->vt = VT_BSTR; v->bstrVal = text(L"relay-" + std::to_wstring(id)); break;
        case UIA_ControlTypePropertyId:
            v->vt = VT_I4;
            v->lVal = !e ? UIA_WindowControlTypeId : e->role == Role::Toggle ? UIA_CheckBoxControlTypeId : e->role == Role::Edit ? UIA_EditControlTypeId
                    : e->role == Role::Row ? UIA_ListItemControlTypeId : e->role == Role::Text ? UIA_TextControlTypeId : UIA_ButtonControlTypeId;
            break;
        case UIA_IsEnabledPropertyId: flag(!e || e->enabled); break;
        case UIA_IsOffscreenPropertyId: flag(e && e->offscreen); break;
        case UIA_IsKeyboardFocusablePropertyId: flag(e && e->focusable && e->enabled); break;
        case UIA_HasKeyboardFocusPropertyId: flag(e && ui_focused() == id && ::GetFocus() == window); break;
        case UIA_IsControlElementPropertyId: case UIA_IsContentElementPropertyId: flag(true); break;
        case UIA_HelpTextPropertyId: if (e && e->role != Role::Edit && !e->value.empty()) { v->vt = VT_BSTR; v->bstrVal = text(e->value); } break;
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** out) override {
        *out = nullptr;
        return id ? S_OK : UiaHostProviderFromHwnd(window, out);
    }

    // IRawElementProviderFragment
    HRESULT STDMETHODCALLTYPE Navigate(NavigateDirection d, IRawElementProviderFragment** out) override {
        *out = nullptr;
        const std::vector<Element>& all = ui_elements();
        int target = 0;
        if (!id) {
            if (all.empty()) return S_OK;
            if (d == NavigateDirection_FirstChild) target = all.front().id;
            if (d == NavigateDirection_LastChild) target = all.back().id;
        } else if (d == NavigateDirection_Parent) {
            *out = make(window, 0);
            return S_OK;
        } else {
            for (size_t i = 0; i < all.size(); i++) {
                if (all[i].id != id) continue;
                if (d == NavigateDirection_NextSibling && i + 1 < all.size()) target = all[i + 1].id;
                if (d == NavigateDirection_PreviousSibling && i) target = all[i - 1].id;
                break;
            }
        }
        if (target) *out = make(window, target);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY** out) override {
        *out = nullptr;
        if (!id) return S_OK;
        int parts[] = {UiaAppendRuntimeId, id};
        *out = SafeArrayCreateVector(VT_I4, 0, 2);
        if (!*out) return E_OUTOFMEMORY;
        for (LONG i = 0; i < 2; i++) SafeArrayPutElement(*out, &i, &parts[i]);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect* out) override {
        const Element* e = find();
        if (id && !e) return UIA_E_ELEMENTNOTAVAILABLE;
        RECT r = e ? ui_screen_rect(*e) : ui_screen_window();
        *out = {(double)r.left, (double)r.top, (double)(r.right - r.left), (double)(r.bottom - r.top)};
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY** out) override { *out = nullptr; return S_OK; }
    HRESULT STDMETHODCALLTYPE SetFocus() override {
        if (!find()) return UIA_E_ELEMENTNOTAVAILABLE;
        ui_set_focus(id);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot** out) override {
        *out = static_cast<IRawElementProviderFragmentRoot*>(make(window, 0));
        return S_OK;
    }

    // IRawElementProviderFragmentRoot
    HRESULT STDMETHODCALLTYPE ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** out) override {
        *out = make(window, ui_hit_screen(x, y));
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetFocus(IRawElementProviderFragment** out) override {
        *out = ui_find(ui_focused()) ? make(window, ui_focused()) : nullptr;
        return S_OK;
    }

    // Patterns. Actions are posted, because one may open a dialog that would block the caller.
    HRESULT activate() {
        const Element* e = find();
        if (!e) return UIA_E_ELEMENTNOTAVAILABLE;
        if (!e->enabled) return UIA_E_ELEMENTNOTENABLED;
        PostMessageW(window, WM_RELAY_ACTIVATE, id, 0);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Invoke() override { return activate(); }
    HRESULT STDMETHODCALLTYPE Toggle() override { return activate(); }
    HRESULT STDMETHODCALLTYPE get_ToggleState(ToggleState* out) override {
        const Element* e = find();
        *out = e && e->on ? ToggleState_On : ToggleState_Off;
        return e ? S_OK : UIA_E_ELEMENTNOTAVAILABLE;
    }
    HRESULT STDMETHODCALLTYPE SetValue(LPCWSTR s) override { return ui_set_text(id, s ? s : L"") ? S_OK : E_INVALIDARG; }
    HRESULT STDMETHODCALLTYPE get_Value(BSTR* out) override {
        const Element* e = find();
        *out = e ? text(e->value) : nullptr;
        return e ? S_OK : UIA_E_ELEMENTNOTAVAILABLE;
    }
    HRESULT STDMETHODCALLTYPE get_IsReadOnly(BOOL* out) override { *out = FALSE; return S_OK; }
    HRESULT STDMETHODCALLTYPE Select() override { return activate(); }
    HRESULT STDMETHODCALLTYPE AddToSelection() override { return activate(); }
    HRESULT STDMETHODCALLTYPE RemoveFromSelection() override { return UIA_E_INVALIDOPERATION; }
    HRESULT STDMETHODCALLTYPE get_IsSelected(BOOL* out) override {
        const Element* e = find();
        *out = e && e->on;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_SelectionContainer(IRawElementProviderSimple** out) override {
        *out = static_cast<IRawElementProviderSimple*>(make(window, 0));
        return S_OK;
    }
};
static Node* make(HWND w, int id) { return new Node(w, id); }

LRESULT access_get_object(HWND w, WPARAM wp, LPARAM lp) {
    Node* root = make(w, 0);
    LRESULT r = UiaReturnRawElementProvider(w, wp, lp, static_cast<IRawElementProviderSimple*>(root));
    root->Release();
    return r;
}
void access_focus_changed(HWND w, int id) {
    if (!UiaClientsAreListening()) return;
    Node* n = make(w, id);
    UiaRaiseAutomationEvent(n, UIA_AutomationFocusChangedEventId);
    n->Release();
}
void access_toggled(HWND w, int id, bool on) {
    if (!UiaClientsAreListening()) return;
    Node* n = make(w, id);
    VARIANT before, after;
    before.vt = after.vt = VT_I4;
    before.lVal = on ? ToggleState_Off : ToggleState_On;
    after.lVal = on ? ToggleState_On : ToggleState_Off;
    UiaRaiseAutomationPropertyChangedEvent(n, UIA_ToggleToggleStatePropertyId, before, after);
    n->Release();
}
void access_layout_changed(HWND w) {
    if (!UiaClientsAreListening()) return;
    Node* n = make(w, 0);
    UiaRaiseStructureChangedEvent(n, StructureChangeType_ChildrenInvalidated, nullptr, 0);
    n->Release();
}
void access_announce(HWND w, const std::wstring& s) {
    if (!UiaClientsAreListening()) return;
    Node* n = make(w, 0);
    BSTR message = text(s), activity = text(L"status");
    UiaRaiseNotificationEvent(n, NotificationKind_ActionCompleted, NotificationProcessing_MostRecent, message, activity);
    SysFreeString(message);
    SysFreeString(activity);
    n->Release();
}
void access_close(HWND w) { UiaReturnRawElementProvider(w, 0, 0, nullptr); }
