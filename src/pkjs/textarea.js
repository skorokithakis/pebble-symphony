// Clay has no multi-line input. It copies this object's source into the settings page,
// so it must not refer to anything outside itself.
module.exports = {
  name: 'textarea',
  // Borrows the text input's classes, so that both fields are laid out the same way.
  template: '<div class="component component-input">' +
    '<label class="tap-highlight">' +
    '<span class="label">{{{label}}}</span>' +
    '<span class="input">' +
    '<textarea data-manipulator-target rows="5" style="display: block; box-sizing: border-box; ' +
    'width: 100%; font: inherit; color: inherit; background: #333; border: 0; ' +
    'border-radius: 0.25rem; padding: 0.35rem 0.5rem"></textarea>' +
    '</span>' +
    '</label>' +
    '{{if description}}<div class="description">{{{description}}}</div>{{/if}}' +
    '</div>',
  manipulator: 'val',
  defaults: {label: '', description: ''},
};
