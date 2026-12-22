const requestTimeoutMilliseconds = 15000;

const listedStates = [
  'Needs Input',
  'QA',
  'In Progress',
];

// The settings page gets a copy of this function's source, so it must not refer to
// anything outside itself. Returns null unless the text is a usable HTTPS base URL.
function normaliseUrl(text) {
  const match = /^https:\/\/([a-z0-9._-]+|\[[0-9a-f:.]+\])(:\d{1,5})?(\/[^\s?#\\]*)?$/i
    .exec(String(text).trim());
  if (!match) {
    return null;
  }
  const port = match[2] ? Number(match[2].slice(1)) : 443;
  if (port < 1 || port > 65535) {
    return null;
  }
  return 'https://' + match[1].toLowerCase() + (port === 443 ? '' : ':' + port) +
    (match[3] || '').replace(/\/+$/, '');
}

// The settings page gets a copy of this function's source, so it must not refer to
// anything outside itself. Returns null unless the text is a Symphony ticket list.
function parseTickets(text) {
  let body;
  try {
    body = JSON.parse(text);
  } catch (error) {
    // A proxy in front of Symphony can answer with its own page.
    return null;
  }
  if (!body || !Array.isArray(body.tickets)) {
    return null;
  }
  const wellFormed = body.tickets.every(function(ticket) {
    return ticket && typeof ticket.id === 'string' && typeof ticket.title === 'string' &&
      typeof ticket.state === 'string' && typeof ticket.state_changed_at === 'string' &&
      typeof ticket.unread === 'boolean';
  });
  return wellFormed ? body.tickets : null;
}

function isQuestion(card) {
  return card && typeof card.kind === 'string' && typeof card.question === 'string' &&
    Array.isArray(card.options) && card.options.every(function(option) {
      return option && typeof option.label === 'string';
    });
}

function parseTicket(text) {
  let ticket;
  try {
    ticket = JSON.parse(text);
  } catch (error) {
    // A proxy in front of Symphony can answer with its own page.
    return null;
  }
  const wellFormed = ticket && typeof ticket.id === 'string' &&
    typeof ticket.description === 'string' && typeof ticket.created_at === 'string' &&
    Array.isArray(ticket.allowed_actions) &&
    Array.isArray(ticket.comments) && ticket.comments.every(function(comment) {
      return comment && typeof comment.id === 'string' && typeof comment.body === 'string' &&
        typeof comment.author === 'string' && typeof comment.created_at === 'string' &&
        Array.isArray(comment.questions) && comment.questions.every(isQuestion);
    });
  return wellFormed ? ticket : null;
}

function send(connection, method, path, body, callback) {
  const request = new XMLHttpRequest();
  const unreachable = function() {
    callback('Cannot reach the Symphony server.');
  };
  try {
    request.open(method, connection.url + path);
  } catch (error) {
    // Some phones refuse an address here that looks valid, such as a malformed IPv6 one.
    unreachable();
    return;
  }
  request.setRequestHeader('Authorization', 'Bearer ' + connection.token);
  if (body !== null) {
    request.setRequestHeader('Content-Type', 'application/json');
  }
  request.timeout = requestTimeoutMilliseconds;
  request.onerror = unreachable;
  request.ontimeout = unreachable;
  // What the server says is never shown, because it could repeat the token back.
  request.onload = function() {
    if (request.status === 200 || request.status === 201) {
      callback(null, request.responseText);
    } else if (request.status === 401) {
      callback('The API token was refused.', null, request.status);
    } else {
      callback('The server reported an error.', null, request.status);
    }
  };
  request.send(body);
}

function get(connection, path, parse, callback) {
  send(connection, 'GET', path, null, function(error, text) {
    if (error) {
      callback(error);
      return;
    }
    const result = parse(text);
    if (!result) {
      callback('The server did not answer like Symphony. Check the URL.');
      return;
    }
    callback(null, result);
  });
}

function ticketPath(id) {
  return '/api/v1/tickets/' + encodeURIComponent(id);
}

// Calls back once, with the first error or with the tickets of all listed states.
function fetchTickets(connection, callback) {
  let tickets = [];
  let remaining = listedStates.length;
  let failed = false;
  listedStates.forEach(function(state) {
    const path = '/api/v1/tickets?state=' + encodeURIComponent(state);
    get(connection, path, parseTickets, function(error, found) {
      if (failed) {
        return;
      }
      if (error) {
        failed = true;
        callback(error);
        return;
      }
      tickets = tickets.concat(found);
      remaining--;
      if (remaining === 0) {
        callback(null, tickets);
      }
    });
  });
}

function fetchTicket(connection, id, callback) {
  get(connection, ticketPath(id), parseTicket, callback);
}

function markSeen(connection, ticketId, commentId) {
  const body = JSON.stringify({comment_id: commentId});
  send(connection, 'POST', ticketPath(ticketId) + '/seen', body, function(error) {
    if (error) {
      // The ticket stays unread, which is the safe way to fail.
      console.log('Could not mark a reply as seen.');
    }
  });
}

// Posts a reply or a state action. Calls back with null, or with what the user can do.
function perform(connection, ticketId, action, text, key, callback) {
  const reply = action === 'reply';
  const path = ticketPath(ticketId) + (reply ? '/comments' : '/actions');
  const body = reply ? {body: text, idempotency_key: key} : {action: action};
  const refusals = {
    400: 'Symphony refused the request.',
    404: 'The ticket no longer exists.',
    409: reply ?
      'The ticket does not take replies now. The agent may be working.' :
      'The ticket has changed, and this is no longer allowed.',
  };
  send(connection, 'POST', path, JSON.stringify(body), function(error, response, status) {
    callback(error ? refusals[status] || error : null);
  });
}

module.exports = {
  perform: perform,
  normaliseUrl: normaliseUrl,
  parseTickets: parseTickets,
  fetchTickets: fetchTickets,
  fetchTicket: fetchTicket,
  markSeen: markSeen,
};
