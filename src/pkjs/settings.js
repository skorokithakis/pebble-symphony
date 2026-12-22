// The token is stored apart from the other settings, because Clay puts those into the
// URL of the settings page.
const symphony = require('./symphony');

const settingsKey = 'clay-settings';
const credentialKey = 'credential';
const generationKey = 'server-generation';
const defaultReplies = require('./config.json')[2].items[1].defaultValue;

function read(key) {
  return JSON.parse(localStorage.getItem(key)) || {};
}

// Stores what the settings page returned. A blank token keeps the saved one, but only
// for the server it was entered for.
function save(response) {
  const values = JSON.parse(response.charAt(0) === '{' ? response : decodeURIComponent(response));
  const url = values.SymphonyUrl.value.trim();
  const server = symphony.normaliseUrl(url);
  const token = values.ApiToken.value.trim();
  if (token) {
    localStorage.setItem(credentialKey, JSON.stringify({server: server, token: token}));
  } else if (read(credentialKey).server !== server) {
    localStorage.removeItem(credentialKey);
  }
  // Counted rather than derived from the URL, so that going back to an earlier server also
  // leaves behind whatever was opened before.
  if (server !== symphony.normaliseUrl(read(settingsKey).SymphonyUrl || '')) {
    localStorage.setItem(generationKey, String(Number(generation()) + 1));
  }
  localStorage.setItem(settingsKey, JSON.stringify({
    SymphonyUrl: url,
    CannedReplies: values.CannedReplies.value,
  }));
}

// Names the current server to the watch, which sends it back with everything about a ticket.
function generation() {
  return localStorage.getItem(generationKey) || '0';
}

function cannedReplies() {
  const saved = read(settingsKey).CannedReplies;
  return String(saved === undefined ? defaultReplies : saved)
    .split('\n')
    .map(function(line) {
      return line.replace(/[\u0000-\u001f\u007f]+/g, ' ').trim();
    })
    .filter(Boolean);
}

// Returns {url, token, stamp}, or {error} for settings that cannot be used, or null when the
// URL or token is missing.
function connection() {
  const url = read(settingsKey).SymphonyUrl;
  if (!url) {
    return null;
  }
  const server = symphony.normaliseUrl(url);
  if (!server) {
    return {error: 'The URL must be https://, without a user name, query or fragment.'};
  }
  const credential = read(credentialKey);
  if (credential.server !== server) {
    return null;
  }
  if (!/^[\x21-\x7e]+$/.test(credential.token)) {
    return {error: 'The API token has characters that are not allowed.'};
  }
  return {url: server, token: credential.token, stamp: generation()};
}

module.exports = {
  save: save,
  connection: connection,
  generation: generation,
  cannedReplies: cannedReplies,
};
