# frozen_string_literal: true

require_relative 'profile'
require_relative 'terminal'
require 'open3'

class Installer
  def self.squirrel
    ['/Library', File.join(Dir.home, 'Library')].each do |root|
      app = File.join(root, 'Input Methods/Squirrel.app/Contents')
      return app if File.executable?(File.join(app, 'MacOS/Squirrel'))
    end
    nil
  end

  def self.start
    app = squirrel
    unless app
      brew = (['/opt/homebrew/bin', '/usr/local/bin'] + ENV.fetch('PATH', '').split(':'))
             .select { |dir| dir.start_with?('/') }
             .map { |dir| File.join(dir, 'brew') }
             .find { |path| File.file?(path) && File.executable?(path) }
      releases = 'https://github.com/rime/squirrel/releases'
      unless brew
        abort "未检测到鼠须管和 Homebrew。请安装 Homebrew（https://brew.sh/）后重试，或手动安装鼠须管：#{releases}"
      end

      terminal = Terminal.new { |prompt| print prompt; $stdout.flush; $stdin.readline.strip.downcase }
      begin
        key = terminal.menu('依赖状态  [✗] 鼠须管', { 'i' => '通过 Homebrew 安装鼠须管', 'q' => '退出' },
                            main: true, info: ['brew install --cask squirrel-app', '可能需要管理员授权。安装主题需另行确认。'])
      ensure
        terminal.close
      end
      return puts('已退出') if key == 'q'
      unless system(brew, 'install', '--cask', 'squirrel-app')
        abort "Homebrew 安装未完成，请检查上方输出，或手动安装：#{releases}"
      end
      app = squirrel
      abort "未检测到鼠须管可执行文件，请检查安装结果：#{releases}" unless app
      puts '鼠须管已安装。请在系统设置 → 键盘 → 输入法中启用鼠须管并重新部署。'
      print '完成后按 Enter 进入主题菜单，或输入 q 后回车退出 > '
      $stdout.flush
      return puts('已退出') unless $stdin.readline.strip.empty?
    end
    new(app).run
  end

  def initialize(app, home = Dir.home)
    @app = app
    @dir = File.join(home, 'Library/Rime')
    @backups = File.join(home, 'Library/Application Support/EndfieldIME/backups')
  end

  def ask(message)
    print message
    $stdout.flush
    $stdin.readline.strip.downcase
  end

  def fonts
    result, status = Open3.capture2('/usr/bin/osascript', '-l', 'JavaScript', '-e', <<~JS)
      ObjC.import("AppKit");
      ObjC.deepUnwrap($.NSFontManager.sharedFontManager.availableFonts).join("\\n")
    JS
    raise '无法查询系统字体' unless status.success?
    result.lines.map(&:strip)
  end

  MODES = {
    '深色' => %w[endfield_dark endfield_dark],
    '浅色' => %w[endfield_light endfield_light],
    '跟随系统' => %w[endfield_light endfield_dark]
  }.freeze

  def config(name)
    path = File.join(@dir, 'build', name + '.yaml')
    File.file?(path) ? YAML.safe_load(File.read(path)) : {}
  end

  def schemas
    files = {}
    [File.join(@app, 'SharedSupport'), @dir].each do |root|
      Dir.glob(File.join(root, '*.schema.yaml')).sort.each do |path|
        id = File.basename(path, '.schema.yaml')
        next unless id.match?(/\A[a-zA-Z0-9_-]+\z/)
        meta = YAML.safe_load(File.read(path))['schema']
        next unless meta.is_a?(Hash) && meta['schema_id'] == id
        files[id] = meta['name'].to_s.gsub(/[[:cntrl:]]/, '')
      rescue Psych::Exception, TypeError, NoMethodError
        next
      end
    end
    files.sort_by { |id, _| [id == 'rime_ice' ? 0 : 1, id] }.to_h
  end

  def ice_status
    return '未安装雾凇拼音，可选安装 https://github.com/iDvel/rime-ice' unless @schemas.key?('rime_ice')
    return '雾凇拼音未启用，选用后请先保存并重新打开菜单' unless @enabled.include?('rime_ice')
    filters = config('rime_ice.schema').dig('engine', 'filters')
    lua = [@dir, File.join(@app, 'SharedSupport')].map { |r| File.join(r, 'lua/corrector.lua') }.find { |f| File.file?(f) }
    return if Array(filters).any? { |f| f.match?(/\Alua_filter@\*?corrector(?:@|$)/) } &&
              lua && File.read(lua).match?(/get_bool\s*\(\s*['"]translator\/keep_comments['"]/)
    '雾凇拼音未加载兼容的 corrector'
  rescue SystemCallError, Psych::Exception, TypeError, NoMethodError
    '无法确认雾凇拼音兼容性'
  end

  def select(title, choices, current)
    rows = {}
    choices.each_with_index do |(id, label), i|
      rows[(i + 1).to_s] = "#{label}#{id == current ? '  [当前]' : ''}"
    end
    active = choices.keys.index(current)
    key = @terminal.menu(title, rows, current: active && (active + 1).to_s)
    key == 'q' ? current : choices.keys.fetch(key.to_i - 1)
  end

  def choose_font(preference)
    loop do
      names = fonts
      return '鸿蒙黑体' if names.include?('HarmonyOS_Sans_SC') && preference != '苹方'
      return '苹方' if names.include?('PingFangSC-Regular') && preference == '苹方'
      rows = { 'r' => '安装后重新检测' }
      rows['p'] = '改用苹方' if names.include?('PingFangSC-Regular')
      case @terminal.menu('字体检测  /  缺少所选字体', rows, info: [
        '请用字体册安装鸿蒙黑体 Regular',
        'https://developer.huawei.com/consumer/cn/design/resource-V1/'
      ])
      when 'q' then return nil
      when 'p' then return '苹方'
      end
    end
  end

  def changes(options)
    data = File.read(File.join(__dir__, 'endfield.yaml'))
    themes = YAML.safe_load(data)
    @colors = MODES.fetch(options['mode'])
    patch = { 'style/color_scheme' => @colors.first, 'style/color_scheme_dark' => @colors.last }
    @expected = {}
    %w[endfield_dark endfield_light].each do |name|
      variant = name.dup
      variant << '_pingfang' if options['font'] == '苹方'
      variant << '_stacked' if options['layout'] == '纵排'
      patch["preset_color_schemes/#{name}"] = "{__include: 'endfield:/#{variant}'}"
      expected = themes.fetch(variant).dup
      while (parent = expected.delete('__include'))
        expected = themes.fetch(parent).merge(expected)
      end
      @expected[name] = expected
    end
    result = { 'endfield.yaml' => data, 'squirrel.custom.yaml' => patch }
    @order = nil
    id = options['schema']
    if id && id == @profile.settings&.dig('schema') && (!@schemas.key?(id) || !@enabled.include?(id))
      result['default.custom.yaml'] = :preserve
    elsif id
      raise '所选方案已不可用' unless @schemas.key?(id)
      list = config('default').fetch('schema_list')
      top = list.find { |item| item['schema'] == id } || { 'schema' => id }
      ordered = [top] + list.reject { |item| item['schema'] == id }
      @order = ordered.map { |item| item['schema'] }
      result['default.custom.yaml'] = { 'schema_list' => JSON.generate(ordered, space: ' ') }
    end
    @comments = nil
    if !options['comments'].nil? && ice_status
      result['rime_ice.custom.yaml'] = :preserve
    elsif !options['comments'].nil?
      @comments = options['comments']
      result['rime_ice.custom.yaml'] = { 'translator/keep_comments' => @comments.to_s }
    end
    result
  end

  def applied?(options)
    cfg = config('squirrel')
    return false unless cfg.fetch('style').values_at('color_scheme', 'color_scheme_dark') == @colors
    @expected.each do |name, expected|
      actual = cfg.dig('preset_color_schemes', name)
      return false unless expected.all? { |k, v| actual[k] == v }
    end
    if @order
      return false unless config('default').fetch('schema_list').map { |s| s['schema'] } == @order
      return false unless config(options['schema'] + '.schema').dig('schema', 'schema_id') == options['schema']
    end
    @comments.nil? || config('rime_ice.schema').dig('translator', 'keep_comments') == @comments
  rescue SystemCallError, Psych::Exception, KeyError, TypeError, NoMethodError
    false
  end

  def reload
    system(File.join(@app, 'MacOS/Squirrel'), '--reload')
  end

  def save(options)
    files = options ? changes(options) : {}
    @profile.apply(options, files) do |step|
      case step
      when :check then options && applied?(options)
      when :rollback
        warn '已恢复原文件。'
        warn '请在鼠须管菜单手动重新部署。' unless reload
      when :deploy
        raise '重新部署失败' unless reload
        next unless options
        120.times do
          break if applied?(options)
          sleep 0.5
        end
        raise '部署验证超时' unless applied?(options)
      end
    end
  end

  def run
    @profile = Profile.new(@dir, @backups)
    installed = @profile.settings
    cfg = config('squirrel')
    mode = MODES.key(cfg.fetch('style', {}).values_at('color_scheme', 'color_scheme_dark'))
    stacked = cfg.dig('preset_color_schemes', 'endfield_dark', 'candidate_list_layout') == 'stacked'
    options = installed ? installed.dup : { 'mode' => mode || '深色', 'layout' => stacked ? '纵排' : '横排', 'font' => '鸿蒙黑体' }
    @schemas = schemas
    @enabled = config('default').fetch('schema_list', []).map { |s| s['schema'] }
    choices = { nil => '沿用原方案列表' }
    @schemas.each { |id, name| choices[id] = "#{name}  #{id}#{@enabled.include?(id) ? ' · 已启用' : ''}" }
    reason = ice_status
    notes = { nil => '沿用原设置', true => '开启', false => '关闭' }
    active_notes = !reason && config('rime_ice.schema').dig('translator', 'keep_comments')
    @terminal = Terminal.new { |prompt| ask(prompt) }
    focus = installed ? '1' : 'i'
    registered = cfg.dig('preset_color_schemes', 'endfield_dark')
    title = "依赖状态  [#{registered ? '✓' : '✗'}] EndfieldIME   [✓] 鼠须管"
    info = []
    info << '按 Enter 安装，安装后可调整设置。' unless installed
    fields = {
      '1' => ['font', %w[鸿蒙黑体 苹方]],
      '2' => ['mode', MODES.keys],
      '3' => ['layout', %w[横排 纵排]]
    }
    fields['5'] = ['comments', notes.keys] unless reason
    info << '已有终末地主题，卸载将恢复接管前的版本。' if !installed && mode
    info << reason if reason
    loop do
      id = options['schema'] || @enabled.first
      scheme = @schemas[id] || id || '未检测到方案'
      scheme = '恢复原方案列表' if installed&.dig('schema') && !options['schema']
      comment = notes[options['comments']]
      if options['comments'].nil?
        comment = installed && !installed['comments'].nil? ? '恢复原设置' : (active_notes ? '开启' : '关闭')
      end
      dirty = installed && options.any? { |key, value| installed[key] != value }
      rows = {
        '1' => ['字体', options['font']],
        '2' => ['主题配色', options['mode']],
        '3' => ['候选排列', options['layout']],
        '4' => ['输入方案', scheme],
        '5' => ['拼音注释', reason ? '不可用' : comment]
      }
      rows['i'] = '安装并应用' unless installed
      rows['u'] = '卸载并恢复接管前设置'
      rows['q'] = dirty ? '保存并退出 *' : '退出'
      disabled = installed ? (reason ? ['5'] : []) : %w[1 2 3 4 5 u]
      focus = @terminal.menu(title, rows, current: focus, info: info, main: true,
                             disabled: disabled, dirty: dirty)
      if fields.key?(focus)
        field, values = fields.fetch(focus)
        labels = field == 'comments' ? notes.values : values
        selected = @terminal.menu(title, rows, current: focus, info: info, main: true,
                                  edit: labels, position: values.index(options[field]), disabled: disabled)
        options[field] = values.fetch(selected) unless selected.nil?
        next
      end
      case focus
      when '4' then options['schema'] = select('输入方案  /  置于列表首位，保留其他方案', choices, options['schema'])
      when 'i', 'q'
        if focus == 'q' && !dirty
          @terminal.close
          return puts('已退出')
        end
        font = choose_font(options['font'])
        next unless font
        options['font'] = font
        @terminal.close
        return save(options)
      when 'u'
        confirm = @terminal.menu('卸载确认', { 'n' => '取消并返回', 'y' => '确认卸载' },
                                 info: ['恢复接管前设置，保留鼠须管和词库。'])
        next unless confirm == 'y'
        @terminal.close
        return save(nil)
      end
    end
  ensure
    @terminal&.close
  end
end

if __FILE__ == $PROGRAM_NAME
  begin
    Installer.start
  rescue Interrupt, EOFError
    warn '操作已取消，未保存。'
    exit 130
  rescue StandardError => e
    abort "操作未完成：#{e.message}"
  end
end
