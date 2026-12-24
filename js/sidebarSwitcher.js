window.SidebarManager = {
    storageKey: 'sidebar_collapsed',
    scrollKey: 'sidebar_scroll_v1',

    // 1. Get current collapsed state
    isCollapsed() {
        return localStorage.getItem(this.storageKey) === 'true';
    },

    // 2. Set collapsed state to HTML & localStorage
    setCollapsed(collapsed) {
        localStorage.setItem(this.storageKey, collapsed ? 'true' : 'false');
        document.documentElement.classList.toggle('sidebar-collapsed', collapsed);
    },

    // 3. Toggle state (mobile: overlay drawer, desktop: collapse rail)
    isMobile() {
        return window.matchMedia('(max-width: 767.98px)').matches;
    },

    isMobileOpen() {
        return document.documentElement.classList.contains('mobile-sidebar-open');
    },

    setMobileOpen(open) {
        document.documentElement.classList.toggle('mobile-sidebar-open', open);
    },

    toggle() {
        if (this.isMobile()) {
            this.setMobileOpen(!this.isMobileOpen());
        } else {
            this.setCollapsed(!this.isCollapsed());
        }
    },

    // 4. Highlight the current active link based on URL
    updateActiveLink() {
        const currentPath = window.location.pathname;
        const links = document.querySelectorAll('#sidebar a[href]');

        let activeLink = null;

        links.forEach((link) => {
            const linkPath = new URL(link.href, window.location.origin).pathname;

            // Match current route (exact or base match depending on your needs)
            const isActive = currentPath === linkPath || (linkPath !== '/' && currentPath.startsWith(linkPath));

            link.classList.toggle('active', isActive);
            if (isActive) {
                link.setAttribute('aria-current', 'page');
                activeLink = link;

                // If the active item is inside a collapsed accordion/dropdown, expand it
                const parentAccordion = link.closest('.sidebar-group');
                if (parentAccordion) {
                    parentAccordion.classList.add('open');
                }
            } else {
                link.removeAttribute('aria-current');
            }
        });

        return activeLink;
    },

    // 5a. Cache the sidebar + nav scroll offsets
    saveScroll() {
        const aside = document.getElementById('sidebar');
        const nav = aside ? aside.querySelector('nav') : null;
        if (!aside && !nav) return;
        try {
            sessionStorage.setItem(this.scrollKey, JSON.stringify({
                aside: aside ? (aside.scrollTop || 0) : 0,
                nav: nav ? (nav.scrollTop || 0) : 0
            }));
        } catch (e) {}
    },

    restoreScroll() {
        let saved = null;
        try { saved = JSON.parse(sessionStorage.getItem(this.scrollKey) || 'null'); }
        catch (e) { saved = null; }
        if (!saved) return false;
        const aside = document.getElementById('sidebar');
        const nav = aside ? aside.querySelector('nav') : null;
        if (aside) aside.scrollTop = saved.aside || 0;
        if (nav) nav.scrollTop = saved.nav || 0;
        return true;
    },

    // 5. Scroll active link into view instantly (fallback when no cache yet)
    scrollToActive(activeElement) {
        const target = activeElement || document.querySelector('#sidebar a.active');
        if (!target || this.isCollapsed()) return;
        const nav = target.closest('nav');
        if (nav && nav.scrollHeight > nav.clientHeight) {
            const tr = target.getBoundingClientRect();
            const nr = nav.getBoundingClientRect();
            if (tr.top < nr.top) nav.scrollTop -= (nr.top - tr.top);
            else if (tr.bottom > nr.bottom) nav.scrollTop += (tr.bottom - nr.bottom);
            return;
        }
        const aside = document.getElementById('sidebar');
        if (aside && aside.scrollHeight > aside.clientHeight) {
            const tr = target.getBoundingClientRect();
            const ar = aside.getBoundingClientRect();
            if (tr.top < ar.top) aside.scrollTop -= (ar.top - tr.top);
            else if (tr.bottom > ar.bottom) aside.scrollTop += (tr.bottom - ar.bottom);
        }
    },

    // 6. Position tooltips when collapsed
    positionTooltips() {
        if (!this.isCollapsed()) return;

        const triggers = document.querySelectorAll('#sidebar .group\\\/item, #sidebar .user-card');
        triggers.forEach((trigger) => {
            const tooltip = trigger.querySelector('.sidebar-tooltip');
            if (!tooltip) return;

            trigger.addEventListener('mouseenter', () => {
                const rect = trigger.getBoundingClientRect();
                tooltip.style.left = (rect.right + 8) + 'px';
                tooltip.style.top = (rect.top + rect.height / 2) + 'px';
                tooltip.style.transform = 'translateY(-50%)';
            });
        });
    },

    // 7. Initialization
    init() {
        // Sync state
        this.setCollapsed(this.isCollapsed());

        // Restore cached sidebar position instantly; only scroll the
        // active link when this tab has no cached position yet.
        const hadScroll = this.restoreScroll();
        const active = this.updateActiveLink();
        if (!hadScroll) this.scrollToActive(active);
        this.saveScroll();

        // Position tooltips
        this.positionTooltips();

        // Keep the position cached across route changes.
        const aside = document.getElementById('sidebar');
        const nav = aside ? aside.querySelector('nav') : null;
        if (aside) aside.addEventListener('scroll', () => this.saveScroll(), { passive: true });
        if (nav) nav.addEventListener('scroll', () => this.saveScroll(), { passive: true });
        window.addEventListener('pagehide', () => this.saveScroll());
        window.addEventListener('beforeunload', () => this.saveScroll());
        document.addEventListener('click', (e) => {
            if (e.target && e.target.closest && e.target.closest('#sidebar a[href]')) {
                this.saveScroll();
            }
        }, true);

        // Bind toggle buttons (any element with data-sidebar-toggle)
        document.querySelectorAll('[data-sidebar-toggle]').forEach((btn) => {
            btn.addEventListener('click', () => this.toggle());
        });

        // Close the mobile overlay (backdrop / any element with data-sidebar-close)
        document.querySelectorAll('[data-sidebar-close]').forEach((el) => {
            el.addEventListener('click', () => this.setMobileOpen(false));
        });

        // Escape closes the mobile drawer
        document.addEventListener('keydown', (e) => {
            if (e.key === 'Escape') this.setMobileOpen(false);
        });

        // Leaving the mobile viewport closes the drawer
        window.addEventListener('resize', () => {
            if (!this.isMobile() && this.isMobileOpen()) this.setMobileOpen(false);
        });
    }
};

// Auto-run on DOM ready
if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', () => window.SidebarManager.init());
} else {
    window.SidebarManager.init();
}
