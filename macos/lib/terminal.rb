# frozen_string_literal: true

require 'io/console'

class Terminal
  BASE = "\e[0;38;5;255;48;5;234m"
  DIM = "\e[38;5;248m"
  SIGNAL = "\e[1;38;5;226m"
  BAR = "\e[1;38;5;232;48;5;226m"

  SECTIONS = { '1' => '外观', '4' => '输入', 'i' => '操作', 'u' => '操作' }.freeze

  def initialize(&reader)
    @reader = reader
    @interactive = $stdin.tty? && $stdout.tty? && ENV['TERM'] != 'dumb'
  end

  def close
    return unless @open
    print "\e[0m\e[?25h\e[?1049l"
    $stdout.flush
    @open = false
  end

  def menu(title, items, current: nil, info: [], main: false, edit: nil, position: nil,
           disabled: [], dirty: false)
    keys = items.keys - disabled
    unless @interactive
      if edit
        choices = edit.each_with_index.to_h { |value, i| [(i + 1).to_s, value] }
        key = menu(items.fetch(current).first, choices)
        return key == 'q' ? nil : key.to_i - 1
      end
      puts title, info
      items.each do |key, label|
        puts "[ #{SECTIONS[key]} ]" if main && section?(key, items)
        puts "  [#{key.upcase}]  #{Array(label).join('  ')}"
      end
      loop do
        key = @reader.call('编号或按键 + Enter · q 返回 > ')
        return 'q' if ["\e", 'q'].include?(key)
        return key if keys.include?(key)
      end
    end

    print "\e[?1049h\e[?25l" unless @open
    @open = true
    index = keys.index(current) || 0
    input = +''
    $stdin.raw do
      loop do
        size = $stdout.winsize
        draw(title, items, items.keys.index(keys[index]), input, info, main, edit && edit[position], disabled, dirty)
        until IO.select([$stdin], nil, nil, 0.2)
          break if $stdout.winsize != size
        end
        next if $stdout.winsize != size
        key = read_key
        next if ((1..9).cover?(size.first) || (1..31).cover?(size.last)) && key != :back
        if edit
          case key
          when :back then return nil
          when :enter then return position
          when :left, :right
            position = (position + (key == :left ? -1 : 1)) % edit.size
          end
          next
        end
        case key
        when :back then return 'q'
        when :up, :down
          input.clear
          index = (index + (key == :up ? -1 : 1)) % keys.size
        when :erase then input.chop!
        when :enter
          return keys[index] if input.empty?
          return input if keys.include?(input) || input == 'q'
          input.clear
        when String
          input << key if input.size < 8
        end
      end
    end
  end

  private

  def section?(key, items)
    SECTIONS.key?(key) && !(key == 'u' && items.key?('i'))
  end

  def read_key
    case (byte = $stdin.getbyte)
    when nil, 3, 4 then raise Interrupt
    when 10, 13 then :enter
    when 8, 127 then :erase
    when 27
      return :back unless IO.select([$stdin], nil, nil, 0.08)
      return unless [91, 79].include?($stdin.getbyte)
      # Consume the complete CSI/SS3 sequence, including modifier keys.
      while IO.select([$stdin], nil, nil, 0.08)
        code = $stdin.getbyte
        next unless code && code >= 64
        return { 65 => :up, 66 => :down, 67 => :right, 68 => :left }[code]
      end
    when 32..126 then byte.chr.downcase
    end
  end

  # Center by terminal cells: a CJK glyph takes two columns.
  def fit(text, width, center: false, pad: false)
    result = +''
    text.to_s.gsub(/[[:cntrl:]]/, '').each_char do |char|
      cells = char.match?(/[[:ascii:]✓✗↑↓←→·┌─┐│└┘]/) ? 1 : 2
      break if cells > width
      width -= cells
      result << char
    end
    return result + ' ' * width if pad
    return result unless center
    left = width / 2
    ' ' * left + result + ' ' * (width - left)
  end

  def draw(title, items, index, input, info, main, editing, disabled, dirty)
    rows, cols = $stdout.winsize
    rows = 24 if rows.zero?
    cols = 80 if cols.zero?
    if rows < 10 || cols < 32
      $stdout.write("#{BASE}\e[H\e[2JResize: 32x10+")
      $stdout.flush
      return
    end
    padding = cols >= 64 ? 2 : 1
    width = cols - 2 * padding
    left = padding + 1
    info = info.take(rows - 10)
    count = rows - info.size - 8
    sections = main && count >= items.size + SECTIONS.values.uniq.size
    first = [[index - count / 2, items.size - count].min, 0].max
    frame = +"#{BASE}\e[H\e[2J"
    line = lambda do |row, style, text, pad = false|
      frame << "\e[#{row};#{left}H#{BASE}#{style}#{fit(text, width, pad: pad)}"
    end
    line.call(1, BAR, ' // ENDFIELD IME ')
    frame << BASE << '   SQUIRREL ' << DIM << '/ macOS' if width >= 40
    line.call(2, DIM, '┌' + '─' * (width - 2) + '┐')
    title = title.gsub('EndfieldIME', 'IME').gsub('   ', ' ') if main && width < 42
    title = title.delete('[]').gsub('  ', ' ') if main && width < 34
    caption = fit(title, width - 4)
    caption.gsub!(/[✓✗]/) { |mark| SIGNAL + mark + BASE } if main
    line.call(3, DIM, '│ ')
    frame << BASE << caption
    frame << "\e[3;#{left + width - 1}H#{DIM}│"
    line.call(4, DIM, '└' + '─' * (width - 2) + '┘')
    info.each_with_index { |value, i| line.call(i + 5, DIM, value) }
    row = info.size + 5
    items.to_a.slice(first, count).each_with_index do |(key, label), i|
      active = first + i == index
      if sections && section?(key, items)
        line.call(row, SIGNAL, "[ #{SECTIONS[key]} ] " + '─' * width)
        row += 1
      end
      prefix = "#{active ? '>' : ' '} [#{key.upcase}] "
      style = active && !editing ? BAR : ''
      style = "\e[38;5;242m" if disabled.include?(key)
      if label.is_a?(Array)
        name, value = label
        heading = prefix + name + ' ' * (8 - name.length * 2)
        span = [16, width - 19].min
        note = key == '5' && width >= 57 ? '   仅支持「雾凇拼音」' : ''
        if active && editing
          line.call(row, '', heading + ' ')
          frame << BAR << " ←#{fit(editing, span, center: true)}→ " << BASE << DIM << note
        else
          line.call(row, style, "#{heading} 【#{fit(value, span, center: true)}】#{note}", active)
        end
      else
        line.call(row, style, prefix + label, active)
      end
      row += 1
    end
    line.call(rows - 3, DIM, '─' * width)
    if editing
      line.call(rows - 2, '', '← → 切换  Enter 选定  Esc 取消')
      line.call(rows - 1, SIGNAL, "[ EDIT ]  #{editing}")
    else
      help = main ? 'Esc 退出' : 'Esc 返回'
      help = 'Esc 保存退出  Ctrl+C 放弃' if main && dirty
      hint = dirty && width < 50 ? help : "↑ ↓ 移动  Enter 确认  #{help}"
      line.call(rows - 2, DIM, hint)
      invalid = !(items.keys - disabled + ['q']).any? { |k| k.start_with?(input) }
      line.call(rows - 1, SIGNAL, "CMD  >  #{input.upcase}_#{invalid ? '   无效输入' : ''}")
    end
    $stdout.write(frame)
    $stdout.flush
  end
end
