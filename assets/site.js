// Click-to-load YouTube (privacy-enhanced mode). No request to YouTube before the click.
document.addEventListener("click", function (e) {
  var b = e.target.closest && e.target.closest("[data-yt]");
  if (!b) return;
  var f = document.createElement("iframe");
  f.src = "https://www.youtube-nocookie.com/embed/" + b.getAttribute("data-yt") + "?autoplay=1&rel=0";
  f.title = b.getAttribute("data-title") || "Video";
  f.allow = "autoplay; encrypted-media; picture-in-picture; fullscreen";
  f.allowFullscreen = true;
  f.setAttribute("referrerpolicy", "strict-origin-when-cross-origin");
  b.replaceWith(f);
});
// Open the full changelog of a release when the address points into it (#v2.0.0-full or an anchor inside it).
function openFromHash() {
  if (!location.hash) return;
  var el = document.getElementById(decodeURIComponent(location.hash.slice(1)));
  var d = el && (el.tagName === "DETAILS" ? el : el.closest && el.closest("details"));
  if (d && !d.open) { d.open = true; el.scrollIntoView(); }
}
window.addEventListener("hashchange", openFromHash);
document.addEventListener("DOMContentLoaded", openFromHash);
