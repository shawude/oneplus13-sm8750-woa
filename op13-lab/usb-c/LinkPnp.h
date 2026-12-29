#pragma once
// Snapshot of the bound controller. Never rescan the root tree or a host.
struct LinkPnp {
    DEVINST parent;
    bool controllerStarted;
    bool child;
    bool childStarted;
    ULONG childProblem;
    DWORD childNt;
    ULONG children;    // All direct children, including unrecognized functions.
    CONFIGRET query;   // First unexpected CM error. An empty child list is normal.
};

static void linkPnpError(LinkPnp &s, CONFIGRET code) {
    if (s.query == CR_SUCCESS) s.query = code;
}

// Only the link worker calls this. Keep variable-length property data off the
// freestanding ARM64 stack. Validate the returned byte count before parsing.
static bool linkPnpProperty(LinkPnp &s, DEVINST d, ULONG property, const WCHAR *expected) {
    static WCHAR data[4096];
    ULONG bytes = sizeof(data), type = 0;
    CONFIGRET c = CM_Get_DevNode_Registry_PropertyW(d, property, &type, data, &bytes, 0);
    if (c == CR_NO_SUCH_VALUE) return false; // e.g. no service on a new PDO
    if (c != CR_SUCCESS) { linkPnpError(s, c); return false; }
    const bool multi = property != CM_DRP_SERVICE;
    const DWORD tail = multi ? 2 * sizeof(WCHAR) : sizeof(WCHAR);
    if (type != (multi ? REG_MULTI_SZ : REG_SZ) || bytes < tail ||
        bytes > sizeof(data) || bytes % sizeof(WCHAR) ||
        !match((const BYTE *)data + bytes - tail, (const BYTE *)L"\0", tail)) {
        linkPnpError(s, CR_INVALID_DATA);
        return false;
    }
    for (const WCHAR *p = data; *p; p += lstrlenW(p) + 1) {
        if (!lstrcmpiW(p, expected)) return true;
        if (!multi) break;
    }
    return false;
}

static LinkPnp inspectLinkPnp() {
    LinkPnp s{};
    if (!starts(controller, L"ACPI\\PNP0D10\\")) {
        s.query = CR_INVALID_DEVICE_ID;
        return s;
    }
    DEVINST parent = 0, current = 0;
    s.query = CM_Locate_DevNodeW(&parent, controller, CM_LOCATE_DEVNODE_NORMAL);
    if (s.query) return s;
    if (!linkPnpProperty(s, parent, CM_DRP_SERVICE, L"ufxsynopsys")) {
        linkPnpError(s, CR_INVALID_DATA);
        return s;
    }
    ULONG flags = 0, problem = 0;
    s.query = CM_Get_DevNode_Status(&flags, &problem, parent, 0);
    if (s.query) return s;
    s.parent = parent;
    s.controllerStarted = (flags & DN_STARTED) != 0 && !(flags & DN_HAS_PROBLEM) && !problem;

    static const WCHAR id[] = L"USBFN\\GENERICUSBFN";
    CONFIGRET c = CM_Get_Child(&current, parent, 0);
    while (c == CR_SUCCESS) {
        // Bound a changing tree to the USB interface number space.
        if (current == parent || s.children >= 256) {
            linkPnpError(s, CR_INVALID_NODELIST);
            return s;
        }
        ++s.children;
        if (linkPnpProperty(s, current, CM_DRP_HARDWAREID, id) ||
            linkPnpProperty(s, current, CM_DRP_COMPATIBLEIDS, id) ||
            linkPnpProperty(s, current, CM_DRP_SERVICE, L"genericusbfn")) {
            flags = problem = 0;
            CONFIGRET status = CM_Get_DevNode_Status(&flags, &problem, current, 0);
            if (status) linkPnpError(s, status);
            // Prefer a failing function if multiple children match.
            if (!s.child || (!s.childProblem && problem)) {
                s.childStarted = !status && (flags & DN_STARTED) != 0;
                s.childProblem = status ? 0 : problem;
                if (s.childProblem) {
                    WCHAR instance[MAX_DEVICE_ID_LEN] = {};
                    status = CM_Get_Device_IDW(current, instance, ARRAYSIZE(instance), 0);
                    if (status) linkPnpError(s, status);
                    else s.childNt = problemStatus(instance);
                }
            }
            s.child = true;
        }
        DEVINST next = 0;
        c = CM_Get_Sibling(&next, current, 0);
        if (!c && next == current) {
            linkPnpError(s, CR_INVALID_NODELIST);
            return s;
        }
        current = next;
    }
    if (c != CR_NO_SUCH_DEVNODE) linkPnpError(s, c);
    return s;
}

// A previous run may have deactivated the USBFN bus. Re-enumerating an
// already empty, running UFX instance does not re-create the function PDO.
// Only diagnose this after the matching service/configuration was verified.
static bool previousLinkEmpty(const LinkPnp &s) {
    return !s.query && s.controllerStarted && s.parent && !s.child && !s.children;
}

// C3 reported a healthy controller but no PDO. Ask PnP once to refresh only
// its children. An accepted request is not evidence that any child started.
static bool refreshEmptyController(const LinkPnp &s,bool &attempted,CONFIGRET &result) {
    if(attempted || !previousLinkEmpty(s))return false;
    attempted=true;
    result=CM_Reenumerate_DevNode(s.parent,CM_REENUMERATE_ASYNCHRONOUS);
    return true;
}
