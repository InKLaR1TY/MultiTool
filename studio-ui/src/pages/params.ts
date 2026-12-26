import type {Param} from '../catalog'
import {segmented, slider, textInput} from '../controls'
import {known, s} from '../i18n'
import type {Value} from '../model'
import type {Row} from '../rows'

export function paramRow(param: Param, value: Value | undefined, change: (value: Value) => void): Row {
  const label = s(param.label ?? 'param.' + param.id)
  const current = value ?? param.fallback
  const control = () => {
    if (param.type === 'select') {
      return segmented(label, param.choices!.map(choice => [choice, known(`studio.param.${param.id}.${choice}`) ? s(`param.${param.id}.${choice}`) : choice.toUpperCase()]), String(current), change)
    }
    if (param.type === 'int') return slider(label, Number(current), param.low!, param.high!, '', change)
    return textInput(label, String(current), change, {width: 280, mono: true, limit: 512, valid: searchTemplate, message: s('param.template.invalid')})
  }
  return {label, control}
}

export function searchTemplate(value: string): boolean {
  if (!/^https?:\/\/[^/?#{}\s]+[/?#][^\s]*$/i.test(value)) return false
  return value.split('{query}').length === 2
}
