p = 'fh2-mod-platform/src/settings.cpp'
s = open(p, encoding='utf-8').read()


def rep(o, n):
    global s
    assert o in s, o[:80]
    s = s.replace(o, n, 1)


# the flow: back from a mod page goes through a sticky check
rep('''    // the page's state: ui_screens' show_hud_options, or (write_screens_flow) a copy of it that can also leave the
    // pause menu altogether (close_menus): its exit_to_hud goes where the pause menu's own B goes
    flow.insert(n, g_flow_close ? "<node id=\\"_fh2mod_page\\" state=\\"ui_screens.show_fh2mod_page\\">\\r\\n"
                                  "      <exit id=\\"back\\" target=\\"pause_menu.enterback\\" />\\r\\n"
                                  "      <exit id=\\"exit_to_hud\\" target=\\"unpause_and_exit_to_hud\\" />\\r\\n"
                                  "    </node>\\r\\n\\r\\n    "
                                : "<node id=\\"_fh2mod_page\\" state=\\"ui_screens.show_hud_options\\">\\r\\n"
                                  "      <exit id=\\"back\\" target=\\"pause_menu.enterback\\" />\\r\\n"
                                  "    </node>\\r\\n\\r\\n    ");''', '''    // back from the page: to the pause menu, or (close_menus: a sticky set just before) out of it, where the pause
    // menu's own B goes; the sticky is cleared on the way
    const std::string sticky = kCloseSticky;
    flow.insert(n, "<node id=\\"_fh2mod_page\\" state=\\"ui_screens.show_hud_options\\">\\r\\n"
                   "      <exit id=\\"back\\" target=\\"_fh2mod_page_back\\" />\\r\\n"
                   "    </node>\\r\\n\\r\\n    "
                   "<node id=\\"_fh2mod_page_back\\" state=\\"global.check_bool_sticky\\" name=\\"" + sticky + "\\">\\r\\n"
                   "      <exit id=\\"true\\" target=\\"_fh2mod_page_close\\" />\\r\\n"
                   "      <exit id=\\"false\\" target=\\"pause_menu.enterback\\" />\\r\\n"
                   "      <exit id=\\"unset\\" target=\\"pause_menu.enterback\\" />\\r\\n"
                   "    </node>\\r\\n\\r\\n    "
                   "<node id=\\"_fh2mod_page_close\\" state=\\"global.clear_sticky\\" name=\\"" + sticky + "\\">\\r\\n"
                   "      <exit target=\\"unpause_and_exit_to_hud\\" />\\r\\n"
                   "    </node>\\r\\n\\r\\n    ");''')
rep('''    flow.replace(e, exit.size(), "<exit id=\\"car_packs\\" target=\\"_fh2mod_page\\" />");
    return set_file(&g_owner_mod, "stateflow/pause.xml", flow.data(), flow.size()) != 0;''', '''    flow.replace(e, exit.size(), "<exit id=\\"car_packs\\" target=\\"_fh2mod_page\\" />");
    g_flow_close = set_file(&g_owner_mod, "stateflow/pause.xml", flow.data(), flow.size()) != 0;
    return g_flow_close;''')
# the old event machinery goes
a = s.index('''// ui_screens.xml with a state of ours for the mods' tile pages''')
b = s.index('''// The Marketplace tiles' events go to a node of ours that shows the HUD page (as one of the''')
s = s[:a] + '''// close_menus: a mod page leaves the pause menu for the road. A HUD page can only leave by "back", so back from a mod
// page goes through a sticky check in the flow (write_pause_flow): set, it goes where the pause menu's own B goes
// (unpause_and_exit_to_hud) and clears it; unset, to the pause menu as before. The sticky is one of the game's own
// (stickies are an enum, UISticky): CarMeetEnteredViaQuitShowdownForSolo, a one-shot flag the flows set (pause.xml's
// quit-showdown) and check and clear straight away (car_meet.xml); set here only for the moment it takes the page to
// go back, and cleared on the way. It's set as the flow's add_sticky does (States::AddSticky, 0x140945830): the name to
// its id (0x14087ECA0), the "bool" type (0x1418A1F60, 0x14189FF70), "true" parsed (0x1418A0170, checked 0x1418A20A0),
// a copy (0x141898190) stored in the UI manager's stickies (0x140940720, manager *0x1434E43B8). Then the page goes
// back as B makes it (its vtable +0x518).
bool g_flow_close = false;   // pause.xml has the check
constexpr const char* kCloseSticky = "CarMeetEnteredViaQuitShowdownForSolo";
std::atomic<bool> g_close_wanted{false};
struct MsvcStr {
    union {
        char buf[16];
        const char* ptr;
    };
    std::size_t size, cap;
};
MsvcStr msvc_str(const char* t) {
    MsvcStr m{};
    m.size = std::strlen(t);
    if (m.size < 16) std::memcpy(m.buf, t, m.size + 1), m.cap = 15;
    else m.ptr = t, m.cap = m.size;
    return m;
}
bool set_close_sticky() {
    MsvcStr name = msvc_str(kCloseSticky), data = msvc_str("true");
    int id       = -1;
    reinterpret_cast<void (*)(const MsvcStr*, int*)>(g_base + 0x087ECA0)(&name, &id);
    if (id < 0) return false;
    void* types = reinterpret_cast<void* (*)()>(g_base + 0x18A1F60)();
    void* type  = types ? reinterpret_cast<void* (*)(void*, const char*)>(g_base + 0x189FF70)(types, "bool") : nullptr;
    if (!type) return false;
    alignas(16) uint8_t var[16] = {}, copy[16] = {};
    reinterpret_cast<void (*)(void*, const MsvcStr*, void*)>(g_base + 0x18A0170)(var, &data, type);
    const bool ok = reinterpret_cast<bool (*)(void*)>(g_base + 0x18A20A0)(var);
    if (ok) {
        void* v   = reinterpret_cast<void* (*)(void*, void*)>(g_base + 0x1898190)(copy, var);
        void* mgr = *reinterpret_cast<void**>(g_base + 0x34E43B8);
        if (mgr) reinterpret_cast<void (*)(void*, int, void*)>(g_base + 0x0940720)(mgr, id, v);
    }
    if (void* o = *reinterpret_cast<void**>(var + 8)) (*reinterpret_cast<void (***)(void*)>(o))[3](o);
    return ok;
}
void close_menus_now(void* page) {
    if (!set_close_sticky()) throw 0;
    void** vt = *reinterpret_cast<void***>(page);
    reinterpret_cast<bool (*)(void*)>(vt[0x518 / 8])(page);   // back, as B
}
uintptr_t g_close_fault = 0, g_close_fault_code = 0, g_close_fault_at = 0;
int close_filter(EXCEPTION_POINTERS* ep) {
    g_close_fault      = reinterpret_cast<uintptr_t>(ep->ExceptionRecord->ExceptionAddress);
    g_close_fault_code = ep->ExceptionRecord->ExceptionCode;
    g_close_fault_at   = ep->ExceptionRecord->NumberParameters > 1 ? ep->ExceptionRecord->ExceptionInformation[1] : 0;
    return EXCEPTION_EXECUTE_HANDLER;
}
bool fire_close_guarded(void* page) {
    __try {
        if (!set_close_sticky()) return false;
        void** vt = *reinterpret_cast<void***>(page);
        reinterpret_cast<bool (*)(void*)>(vt[0x518 / 8])(page);   // back, as B
        return true;
    } __except (close_filter(GetExceptionInformation())) {
        char b[160];
        std::snprintf(b, sizeof b, "close_menus: fault %08llX at game+0x%llX (address %llX)", static_cast<unsigned long long>(g_close_fault_code),
                      static_cast<unsigned long long>(g_close_fault - g_base), static_cast<unsigned long long>(g_close_fault_at));
        slog(b);
        return false;
    }
}
bool fire_close(void* page) { return fire_close_guarded(page); }

''' + s[b:]
# no close_menus_now with throw (unused)
a = s.index('void close_menus_now(void* page) {\n    if (!set_close_sticky()) throw 0;')
b = s.index('uintptr_t g_close_fault = 0', a)
s = s[:a] + s[b:]
rep('''    write_screens_flow();   // before pause.xml: its node uses the state if it's there
''', '')
rep('''    ensure_close_event();   // before a mod page can open (its behaviour binds it)
''', '')
# the old helpers left after the Marketplace comment?
for name in ['uintptr_t g_close_fault = 0, g_close_fault_code = 0, g_close_fault_at = 0;']:
    assert s.count(name) == 1, (name, s.count(name))
open(p, 'w', encoding='utf-8').write(s)
print('ok')
