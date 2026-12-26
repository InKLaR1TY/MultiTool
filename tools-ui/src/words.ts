const split = (text: string) => [...new Set(text.trim().split(/\s+/))]

export const russianWords = split(`
абрикос август автор адрес азбука аист айсберг аккорд актер алмаз альбом амбар ананас ангар анкета апельсин аптека арбуз арена армия аромат артист архив астра атлас афиша
багаж бабочка базар байдарка баклан балет балкон банан барабан барсук баржа батон бегемот белка берег береза беседа билет бинокль бисер блокнот блюдце бобер богатырь болото борода ботинок бочка бревно бригада брошюра брусника будка буква букет бульвар бумага буран буфет бутылка бублик
вагон валенок ваниль варенье василек ватрушка ведро велосипед веник веранда вершина веселье ветер ветка вечер вилка виноград вирус витрина вишня водопад водоросль вокзал волна волшебник воробей ворона ворота восток враг время вторник вулкан выбор выдра выставка вышивка вьюга
газета гайка галстук гамак гараж гвоздь генерал герань герой гитара глина глобус голубь гончар горизонт горчица город горох гость град гранит гребень гречка грибник гриб гроза громкость грунт груша губка гусеница гусь гнездо
дверь дворец девятка декабрь дельфин деревня дерево десерт диван диктант диплом дирижер дневник доктор документ долина домик дорога доска дождик дракон дрова друг дублер дудка дупло дуэт душица дымок дыня дятел
ежевика енот ефрейтор ермолка единица ельник
жаба жаворонок жакет желудь жемчуг жених жеребец жернов жетон жилет жираф журавль журнал жук жасмин
забор завод завтрак загадка закат закон залив замок занавес запад запись заря зарплата затея заяц звезда звонок здание зебра зеленщик земля зеркало зерно зима змея зонтик зодиак золото зрачок зубр
игла игра изба известь изумруд икра имбирь индюк иней инжир интерес искра история июль июнь игрушка ирис иволга
кабан кабинет каблук кадушка казак кактус калач калина калитка камень камера камин канал канат капитан капля капуста карандаш каркас карман карта картина карусель каска касса каток качели каша квадрат кедр кирпич кисель кисть клавиша клей клен клубника ключ клюква книга ковер ковш коготь кожура колесо колодец колокол колонна команда комета компас конверт коньки копейка корабль корень корзина корица корова коромысло костер костюм котел кофта кочан кошелек кошка кран крапива краска кредит крепость кресло кристалл крокус кролик крот крупа крыло крыша кувшин кузнец кукла кулак купол курица куртка куст кухня
лабиринт лавка лагерь ладонь ладья ландыш лапша ласточка лебедь левкой легенда лейка лекция лемур лента лепесток лестница леска лето лещ лига лилия лимон линейка лиса листок лифт лицей лодка ложка локоть лопата лосось лотос лошадь луг лужа лукошко луна лучник лыжи лягушка лампа
магазин магнит майка макет малина мандарин манеж марка март маска масло мастер матрос маяк медаль медведь мелодия мельница метель метро мечта мешок миндаль минута миска митинг мишень молния молоко молоток монета море мороз морковь мост мотор мотылек музей музыка муравей мускат мыло мышка мята мяч мармелад
наковальня налим намек напиток нарцисс насос наука небо невеста неделя неон нерпа нитка норка носок ноябрь нырок ножницы номер
облако обложка обруч обувь овес овраг огонь огород огурец одеяло озеро окно окрошка окунь олень олива омлет опера опушка орбита орел орех оркестр осень осина остров отвертка отдых отпуск очки обед овчарка океан
павлин палатка палец палитра палуба памятник панель папка парад паром парус парта паук пейзаж пекарь пенал пенсне перец перо персик песня песок петух печать печка пианино пижама пикник пингвин пирог письмо пихта планета пластина платок племя плот площадь повар погода подвиг подкова поднос подушка поезд полдень полено поляна помидор пончик попугай порог портрет посылка поток почта поэма праздник пристань причал пробка прогулка пруд пряник птица пудинг пузырь пуговица пустыня путник пчела пшеница пятница
работа радио радуга рассвет ракета ракушка рамка ранец растение расческа ребус редис резьба река рельс ремень репейник репка рецепт решетка рисунок робот рогатка родник рожь розетка ромашка роса рояль рубанок рубашка рукав рукавица ручей ручка рыбак рынок рысь рюкзак рябина ряженка
сазан салат салют самовар самолет сандаль сапог сарай сахар свеча свисток светофор север сезон секрет семга сентябрь серебро середина сигнал синица сирень сироп скала скамья сказка скатерть скворец скрипка слива словарь слон смола снег снегирь собака совет сок сокол солнце соловей солома сосна соус спектакль спичка спорт стадион стакан станок старт статуя стекло степь стол страница стрела стрекоза стрелка студент стул суббота сугроб сумка сундук суслик сцена счастье сыр сюжет
табурет тайга таймер такси талант танец тапок тарелка творог театр телега телефон теннис термос тесто тетрадь тигр тишина ткань токарь тополь топор торт тоннель точка трава трактор трамвай тренер тропа труба туман туннель турист тыква тюлень тюльпан
уголек уголь удача удочка ужин узор улей улитка улица улыбка умница университет урожай урок утес утка утро уха учебник ущелье
фабрика факел фантик фара фартук фасад фасоль февраль ферма фиалка фигура филин фильтр финиш флаг флейта фокус фонарь фонтан форель форма формула фотограф фундамент футбол
халат хата хвоя хлеб хобот ход хозяин холм холодильник хомяк хор хоровод храм хребет хрусталь художник хутор
цапля царь цветок цемент центр цепочка цикл цилиндр цирк цитрус цифра цыпленок
чабрец чайка чайник часы чашка чемодан чердак черешня черника чеснок число читатель чудо чулок чтение
шайба шалаш шампунь шарф шахматы шашка шепот шерсть шина шиповник шишка шкаф школа шлюпка шляпа шмель шнурок шоколад шорох шпинат штора шторм шуба шутка
щавель щегол щенок щепка щетка щит щука
экзамен экран экскурсия электрон эскиз эстафета этаж эхо эмаль
юбилей юбка юла юмор юнга юрта
яблоко ягода якорь ямщик январь янтарь ярмарка ясень ястреб ячмень ящерица ящик
`)

export const englishWords = split(`
acorn actor admiral album alley almond amber anchor angle animal ankle answer apple apron arch arena armor arrow artist aspen atlas attic autumn avenue axis azure
bacon badge badger bagel bakery balcony ballad balloon bamboo banana banjo banner barley barrel basil basket beach beacon beaver bench berry bicycle birch biscuit bishop blanket blossom bonnet border bottle boulder bracket branch bread breeze brick bridge bronze broom brother brush bubble bucket buckle buffalo bundle bunker butter button
cabbage cabin cable cactus camel camera canal candle canoe canvas canyon captain caravan carbon career cargo carpet carrot castle cedar cello cement center cereal chain chalk channel chapel chapter cherry chess chicken chimney cider cinema circle citrus clover cobalt coconut coffee comet compass copper coral corner cotton cottage cousin cradle crane crater crayon cream cricket crown crystal cupcake curtain cushion custard cypress
dagger daisy dance dancer desert dessert diamond dinner doctor dolphin donkey dragon drawer dream drizzle drum duck dune dwarf
eagle earth easel echo eclipse editor elbow elephant elevator ember emerald engine envelope equator errand escape evening exhibit explorer eyebrow
fabric falcon family farmer feather fence fern ferry festival fiddle field finch finger fjord flame flannel flask flint flower flute foal folder forest fossil fountain fox fragment freckle friend frost fruit funnel furnace future
galaxy gallery garage garden garlic garnet gazelle gecko geyser giant ginger giraffe glacier glass globe glove goblet goose gopher gorilla granite grape gravel guitar gull gutter
habitat hammer hamster harbor harvest hazel heather hedge helmet hermit heron hickory hockey hollow honey horizon hornet horse hotel hunter husky
iceberg icicle igloo iguana indigo infant inkwell insect island ivory iris item
jacket jaguar jasmine jelly jersey jewel jigsaw jockey journal journey jungle juniper jury jigger
kangaroo kayak kennel kernel kettle keyboard kiosk kitchen kite kitten knight koala knot
ladder ladle lagoon lantern laptop larch laundry lavender leader leaf leather legend lemon leopard letter lettuce library lilac lily linen lizard lobster locket lotus lumber lunch lynx
magnet mammoth mango mansion maple marble market marmot mask meadow medal melody melon mentor meteor midnight mineral minnow mirror mitten monkey monsoon mosaic moss motor mountain muffin museum mushroom music mustard myth
napkin narwhal nature nebula necklace needle nephew nickel noodle north notebook novel nugget number nurse nutmeg
oasis oatmeal object ocean octopus office olive omelet onion opal opera orange orbit orchard orchid organ otter outpost oven owl oyster orbiter
packet paddle palace palette pancake panda panther papaya paper parade parcel parrot parsley pasture patrol peach peanut pebble pelican pencil penguin pepper piano pickle picnic pigeon pillow pilot pirate planet plaster platform plaza plum pocket poem polar pollen pony poplar poppy portrait potato prairie present printer prism puddle pumpkin puppet puppy puzzle pyramid
quail quarry quartz queen quill quilt quiver quarter
rabbit raccoon radar radio radish rafter raisin ranch raven recipe record reef ribbon ridge ripple river robin robot rocket roller rooster rosemary rowboat ruby rudder runner
saddle saffron sailor salad salmon sandal sapphire satchel saturn scarf school scooter seagull season shadow shelter shepherd shield shovel signal silver singer sketch slipper smoke snail snorkel snow soccer socket sonnet spaniel sparrow spider spinach spoon spring spruce squirrel stadium starfish station statue stone storm stove strawberry stream street student sugar summer summit sunset swallow swan sweater symbol syrup
table tablet talent tango tapestry target teacher teapot temple tennis theater thimble thistle thunder ticket tiger timber toast tomato tortoise tower tractor trail train travel treasure triangle trophy trumpet tulip tundra tunnel turbine turkey turnip turtle tuxedo twig twilight
umbrella uncle unicorn uniform universe upland urchin utensil
valley vanilla vapor vault velvet vendor verse vessel village vineyard violet violin visitor vivid volcano voyage vulture
waffle wagon walnut walrus warden warbler water weasel weather whale wheat whistle willow window winter wizard wolf wonder woodland workshop wreath writer
yacht yarn yellow yogurt yonder
zebra zenith zeppelin zigzag zipper zodiac
`)
