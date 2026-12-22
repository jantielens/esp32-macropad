window.init_fonts_library = function () {
    var root = document.getElementById('font-file-manager');
    if (!root || root.dataset.initialized) return;
    root.dataset.initialized = '1';
    portalFileManagerMount(root, 'fonts', padLoadTypographyFonts);
};
