// Clay copies this function's source into the settings page, so it must not refer to
// anything outside itself.
module.exports = function() {
  const clayConfig = this;

  clayConfig.on(clayConfig.EVENTS.AFTER_BUILD, function() {
    const button = clayConfig.getItemById('testConnection');
    const result = clayConfig.getItemById('testResult');

    // Copied into the page from src/pkjs/symphony.js, so both check the same things.
    const symphony = clayConfig.meta.userData;

    // An empty result would still take up a row.
    result.hide();
    button.on('click', function() {
      result.show();
      const url = symphony.normaliseUrl(clayConfig.getItemByMessageKey('SymphonyUrl').get());
      const token = clayConfig.getItemByMessageKey('ApiToken').get().trim();
      if (!url) {
        result.set('The URL must be https://, without a user name, query or fragment.');
        return;
      }
      if (!/^[\x21-\x7e]+$/.test(token)) {
        result.set('Enter the API token to test the connection.');
        return;
      }
      const request = new XMLHttpRequest();
      // Fires after success, failure and timeout alike, so the test always finishes.
      request.onloadend = function() {
        if (request.status === 0) {
          result.set('Cannot reach the server.');
        } else if (request.status === 401) {
          result.set('The API token was refused.');
        } else if (request.status === 200 && symphony.parseTickets(request.responseText)) {
          result.set('Connected.');
        } else {
          result.set('The server did not answer like Symphony.');
        }
      };
      try {
        request.open('GET', url + '/api/v1/tickets?state=QA');
      } catch (error) {
        // The browser refuses some addresses here, such as a malformed IPv6 one.
        result.set('Cannot reach the server.');
        return;
      }
      request.setRequestHeader('Authorization', 'Bearer ' + token);
      request.timeout = 15000;
      result.set('Testing\u2026');
      request.send();
    });
  });
};
