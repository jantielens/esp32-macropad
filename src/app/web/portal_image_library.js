// portal_image_library.js - Shared image files and slideshow settings.
(function () {
  'use strict';
  var slideshowConfig = null;
  var generation = 0;
  function readConfig(response) {
    return response.json().then(function (body) {
      if (!response.ok) throw new Error(body.message || 'Image library request failed');
      return body;
    });
  }
  window.init_image_library_fragment = function () {
    var instance = ++generation;
    slideshowConfig = null;
    window.portalFileManagerMount(document.getElementById('image-library-files'), 'images');
    var save = document.getElementById('image-library-save');
    var interval = document.getElementById('image-library-interval');
    save.disabled = true;
    function dispose() {
      generation++;
      window.removeEventListener('portal-fragment-leave', dispose);
    }
    window.addEventListener('portal-fragment-leave', dispose);
    fetch('/api/component/image-library/config').then(readConfig).then(function (config) {
      if (instance !== generation) return;
      slideshowConfig = config;
      interval.value = config.interval_seconds;
      save.disabled = false;
    }).catch(function (error) {
      if (instance === generation) showMessage(error.message, 'error');
    });
    save.addEventListener('click', function () {
      if (!slideshowConfig) return;
      var seconds = Number(interval.value);
      if (!Number.isInteger(seconds) || seconds < 0 || seconds > 3600) {
        showMessage('Interval must be between 0 and 3600 seconds', 'error');
        return;
      }
      save.disabled = true;
      fetch('/api/component/image-library/config', {
        method: 'POST', headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ directory: slideshowConfig.directory, interval_seconds: seconds })
      }).then(readConfig).then(function () {
        if (instance === generation) showMessage('Slideshow interval saved', 'success');
      }).catch(function (error) {
        if (instance === generation) showMessage(error.message, 'error');
      }).finally(function () {
        if (instance === generation) save.disabled = false;
      });
    });
  };
}());
