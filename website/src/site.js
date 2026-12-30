// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import { defineMorphIcon } from "morphicons/element";
import {
  ArrowRight,
  ArrowUpRight,
  Box,
  Check,
  ChevronDown,
  ChevronUp,
  FileOutput,
  HardDrive,
  History,
  Info,
  Languages,
  Menu,
  Minus,
  PenTool,
  Plus,
  X,
} from "lucide";

const ICONS = {
  "arrow-right": ArrowRight,
  "arrow-up-right": ArrowUpRight,
  box: Box,
  check: Check,
  "chevron-down": ChevronDown,
  "chevron-up": ChevronUp,
  "file-output": FileOutput,
  "hard-drive": HardDrive,
  history: History,
  info: Info,
  languages: Languages,
  menu: Menu,
  minus: Minus,
  "pen-tool": PenTool,
  plus: Plus,
  close: X,
};

defineMorphIcon();

// Set the icon data after the custom element is defined. Morphicons renders the
// first icon without animation; later state changes morph between the paths.
document.querySelectorAll("morph-icon[data-icon]").forEach((element) => {
  const icon = ICONS[element.dataset.icon];
  if (!icon) return;
  element.spring = "smooth";
  element.reducedMotion = "user";
  element.icon = icon;
});

const header = document.querySelector(".site-header");
const navToggle = document.querySelector("[data-nav-toggle]");
const nav = document.getElementById("primary-nav");
const navToggleIcon = navToggle?.querySelector("morph-icon");
const langMenus = document.querySelectorAll("details.lang-menu");
const navLabels = document.documentElement.lang.startsWith("en")
  ? { open: "Open navigation menu", close: "Close navigation menu" }
  : { open: "打开导航菜单", close: "关闭导航菜单" };

const updateHeader = () => {
  if (header) header.classList.toggle("is-scrolled", window.scrollY > 8);
};

updateHeader();
window.addEventListener("scroll", updateHeader, { passive: true });

const setNavOpen = (open) => {
  if (!navToggle || !nav) return;
  nav.classList.toggle("is-open", open);
  navToggle.setAttribute("aria-expanded", String(open));
  navToggle.setAttribute("aria-label", open ? navLabels.close : navLabels.open);
  document.body.classList.toggle("nav-open", open);
  if (navToggleIcon) navToggleIcon.icon = open ? ICONS.close : ICONS.menu;
  if (open) langMenus.forEach((details) => { details.open = false; });
};

if (navToggle && nav) {
  navToggle.addEventListener("click", () => {
    setNavOpen(!nav.classList.contains("is-open"));
  });

  nav.querySelectorAll("a").forEach((link) => {
    link.addEventListener("click", () => setNavOpen(false));
  });

  document.addEventListener("keydown", (event) => {
    if (event.key === "Escape" && nav.classList.contains("is-open")) {
      setNavOpen(false);
      navToggle.focus();
    }
  });

  document.addEventListener("click", (event) => {
    if (nav.classList.contains("is-open") && header && !header.contains(event.target)) {
      setNavOpen(false);
    }
  });

  window.addEventListener("resize", () => {
    if (window.innerWidth > 920) setNavOpen(false);
  });
}

langMenus.forEach((details) => {
  const chevron = details.querySelector(".lang-menu__chevron");
  const syncChevron = () => {
    if (chevron) chevron.icon = details.open ? ICONS["chevron-up"] : ICONS["chevron-down"];
  };
  syncChevron();
  details.addEventListener("toggle", () => {
    syncChevron();
    if (details.open) setNavOpen(false);
  });
  details.querySelectorAll("a").forEach((link) => {
    link.addEventListener("click", () => { details.open = false; });
  });
});

document.addEventListener("click", (event) => {
  langMenus.forEach((details) => {
    if (details.open && !details.contains(event.target)) details.open = false;
  });
});

document.addEventListener("keydown", (event) => {
  if (event.key !== "Escape") return;
  langMenus.forEach((details) => {
    if (!details.open) return;
    details.open = false;
    details.querySelector("summary")?.focus();
  });
});

// Disclosure state uses the same morph element, from plus to minus.
document.querySelectorAll("details.faq-item").forEach((details) => {
  const icon = details.querySelector(".faq-item__icon");
  if (!icon) return;
  const syncIcon = () => {
    icon.icon = details.open ? ICONS.minus : ICONS.plus;
  };
  syncIcon();
  details.addEventListener("toggle", syncIcon);
});

document.querySelectorAll("[data-current-year]").forEach((node) => {
  node.textContent = String(new Date().getFullYear());
});
